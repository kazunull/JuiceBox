/* Overscan by 6 pixels for drift. Interpolate the blurred 48x48 field once
 * per art change, not per animation frame. Keep the shadow in screen space. */
enum { NP_W=SCREEN_W+12, NP_H=NP_BOTTOM+12, NP_D=420 };
static uint32_t np_bg[NP_H][NP_W],np_under[NP_BOTTOM][SCREEN_W],np_art[NP_D][NP_D];
static uint8_t np_shadow[600][600];
static float field[48][48][3],tmp_field[48][48][3];
static uint32_t np_color[48][48];

size_t np_texture_bytes(void)
{
    return sizeof np_bg+sizeof np_under+sizeof np_art+sizeof np_shadow+sizeof np_glyph+
           sizeof field+sizeof tmp_field+sizeof np_color;
}

static uint32_t np_mix(uint32_t a,uint32_t b,unsigned k)
{
    uint32_t rb=((a&0xff00ff)*(256-k)+(b&0xff00ff)*k)>>8;
    uint32_t g=((a&0xff00)*(256-k)+(b&0xff00)*k)>>8;
    return 0xff000000|(rb&0xff00ff)|(g&0xff00);
}

static void np_prepare_art(const NowPlaying *v)
{
    const UiTexture *t=v->cover && v->cover->px ? v->cover : &s_logo;
    float mean[3]={0};
    memset(field,0,sizeof field);
    for (int y=0;y<NP_D;y++) for (int x=0;x<NP_D;x++) {
        uint32_t c=0xff202020;
        if (t->px && t->w>0 && t->h>0) {
            int u=x*(t->w-1)*256/(NP_D-1),w=y*(t->h-1)*256/(NP_D-1);
            const uint32_t *p=t->px+(w>>8)*t->w+(u>>8);
            int dx=(u>>8)<t->w-1,dy=(w>>8)<t->h-1 ? t->w : 0;
            c=np_mix(np_mix(p[0],p[dx],u&255),np_mix(p[dy],p[dy+dx],u&255),w&255);
        }
        np_art[y][x]=c;
    }
    for (int y=0;y<48;y++) for (int x=0;x<48;x++) {
        for (int j=0;j<4;j++) for (int i=0;i<4;i++) {
            uint32_t c=np_art[(y*4+j)*NP_D/192][(x*4+i)*NP_D/192];
            for (int k=0;k<3;k++) field[y][x][k]+=((c>>(k*8))&255)/16.f;
        }
        for (int k=0;k<3;k++) mean[k]+=field[y][x][k]/2304.f;
    }
    for (int pass=0;pass<6;pass++) {
        for (int y=0;y<48;y++) for (int x=0;x<48;x++) for (int k=0;k<3;k++) {
            float sum=0;
            for (int i=-4;i<=4;i++) {
                int a=((pass&1) ? y : x)+i;
                if (a<0) a=0;
                if (a>47) a=47;
                sum+=(pass&1) ? field[a][x][k] : field[y][a][k];
            }
            tmp_field[y][x][k]=sum/9;
        }
        memcpy(field,tmp_field,sizeof field);
    }
    for (int y=0;y<48;y++) for (int x=0;x<48;x++) {
        float a=(x-23.5f)/23.5f,b=(y-23.5f)/23.5f;
        float vignette=1-.25f*np_unit(a*a+b*b);
        float scrim=1-.30f*np_unit((x-19)/4.f);
        float shade=vignette*scrim*(v->paused ? .90f : 1);
        np_color[y][x]=0xff000000;
        for (int k=0;k<3;k++) {
            float c=5+.32f*field[y][x][k]+(.06f+.035f*a)*mean[k];
            /* Keep even a white album below the contrast ceiling in the lyric column. */
            float limit=110-66*np_unit((x-19)/4.f);
            np_color[y][x]|=(unsigned)fminf(limit,c*shade)<<(8*k);
        }
    }
    int cols[NP_W];
    for (int x=0;x<NP_W;x++) cols[x]=x*47*256/NP_W;
    for (int y=0;y<NP_H;y++) {
        int f=y*47*256/NP_H,i=f>>8;
        uint32_t row[48];
        for (int j=0;j<48;j++) row[j]=np_mix(np_color[i][j],np_color[i+1][j],f&255);
        for (int x=0;x<NP_W;x++) {
            int j=cols[x]>>8;
            np_bg[y][x]=np_mix(row[j],row[j+1],cols[x]&255);
        }
    }
    static int shadow_ready;
    if (!shadow_ready) {
        float weights[600];
        for (int i=0;i<600;i++) {
            float u=np_unit((i<300 ? i : 599-i)/180.f);
            weights[i]=u*u*(3-2*u);
        }
        for (int y=0;y<600;y++) for (int x=0;x<600;x++)
            np_shadow[y][x]=(uint8_t)(166*weights[y]*weights[x]);
        shadow_ready=1;
    }
}

static void np_cover(int x,int y,int d,float alpha,float shadow,int focus)
{
    if (shadow>0) {
        int n=d*600/420,left=x-(n-d)/2,top=y-(n-d)/2+24*d/420;
        for (int j=0;j<n && top+j<NP_BOTTOM;j++) {
            int sy=j*600/n;
            for (int i=0;i<n;i++) {
                if (left+i<0 || top+j<0) continue;
                unsigned a=(unsigned)(np_shadow[sy][i*600/n]*shadow);
                uint32_t *p=s_back+(top+j)*SCREEN_W+left+i;
                *p=blend(*p,0,a);
            }
        }
    }
    int map[NP_D];
    for (int i=0;i<d;i++) map[i]=i*NP_D/d;
    for (int j=0;j<d;j++) {
        int edge=j<d/2 ? j : d-1-j, inset=0;
        if (edge<12) {
            float a=11.5f-edge;
            inset=(int)(12.5f-sqrtf(144-a*a));
        }
        uint32_t *dst=s_back+(y+j)*SCREEN_W+x;
        const uint32_t *src=np_art[map[j]];
        if (d==NP_D && alpha>=1) memcpy(dst+inset,src+inset,(d-2*inset)*4);
        else for (int i=inset;i<d-inset;i++) dst[i]=blend(dst[i],src[map[i]]&0xffffff,(unsigned)(255*alpha));
    }
    round_outline(x/1.5f,y/1.5f,d/1.5f,d/1.5f,8,2.f/3,0xffffff00u|(unsigned)(42*alpha));
    if (focus) round_outline((x-5)/1.5f,(y-5)/1.5f,(d+10)/1.5f,(d+10)/1.5f,11,2,
                             (NP_GREEN<<8)|(unsigned)(255*alpha));
}
