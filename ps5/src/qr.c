#include "party.h"
#include <string.h>
#include <stdlib.h>

/* Version 4-L, byte mode, one RS(100,80) block, mask 0. */
static unsigned gf(unsigned a, unsigned b)
{
    unsigned v = 0;
    for (; b; b >>= 1) {
        if (b & 1) v ^= a;
        a <<= 1;
        if (a & 256) a ^= 0x11d;
    }
    return v;
}

int qr_encode(const char *text, uint8_t m[33][33])
{
    if (!text || !m || strlen(text) > 78) return 0;
    int n = (int)strlen(text);
    uint8_t data[100] = {0}, gen[21] = {1};
    data[0] = 0x40 | (n >> 4);
    data[1] = n << 4;
    for (int i = 0; i < n; i++) {
        unsigned c = (uint8_t)text[i];
        data[i+1] |= c >> 4;
        data[i+2] = c << 4;
    }
    for (int i = n+2; i < 80; i++) data[i] = (i-n)%2 ? 0x11 : 0xec;
    for (int i = 0, root = 1; i < 20; i++, root = gf(root, 2))
        for (int j = i+1; j > 0; j--) gen[j] ^= gf(gen[j-1], root);
    for (int i = 0; i < 80; i++) {
        int f = data[i] ^ data[80];
        memmove(data+80, data+81, 19);
        data[99] = 0;
        for (int j = 0; j < 20; j++) data[80+j] ^= gf(f, gen[j+1]);
    }

    memset(m, 2, 33*33); /* unassigned */
    for (int i = 0; i < 33; i++) m[6][i] = m[i][6] = !(i&1);
    for (int k = 0; k < 4; k++) {
        int cx = k == 3 ? 26 : k == 1 ? 29 : 3;
        int cy = k == 3 ? 26 : k == 2 ? 29 : 3;
        int r = k == 3 ? 2 : 4;
        for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
            if ((unsigned)(cx+i) >= 33 || (unsigned)(cy+j) >= 33) continue;
            int d = abs(i) > abs(j) ? abs(i) : abs(j);
            m[cy+j][cx+i] = k == 3 ? d != 1 : d != 2 && d != 4;
        }
    }
    for (int i = 0; i < 15; i++) {
        int b = (0x77c4 >> i) & 1;
        if (i < 8) m[i < 6 ? i : i+1][8] = m[8][32-i] = b;
        else m[8][i == 8 ? 7 : 14-i] = m[i+18][8] = b;
    }
    m[25][8] = 1;
    int bit = 0, up = 1;
    for (int col = 32; col > 0; col -= 2, up ^= 1) {
        if (col == 6) col--;
        for (int i = 0; i < 33; i++) for (int j = 0; j < 2; j++) {
            int y = up ? 32-i : i, x = col-j;
            if (m[y][x] != 2) continue;
            int b = bit < 800 ? (data[bit/8] >> (7-bit%8)) & 1 : 0;
            m[y][x] = b ^ !((x+y)&1);
            bit++;
        }
    }
    return bit == 807;
}
