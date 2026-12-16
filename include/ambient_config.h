/* Palette und Staerken des Hintergrundleuchtens. */
#pragma once

#define AMB_BASE_R 7
#define AMB_BASE_G 11
#define AMB_BASE_B 13                 /* #070b0d */
#define AMB_LIFT   0.025f             /* leichter Blaugruen-Schimmer in der Mitte */
#define AMB_LIFT_RGB 0x0E7490

/* Vier weiche Lichtflaechen: Farbe, Staerke, Mitte (0..1), Radius (Anteil der Bildbreite) */
typedef struct { unsigned rgb; float power, x, y, radius; int layer; } AmbientLobe;
static const AmbientLobe ambient_lobes[] = {
    {0x4BE09B, 0.120f, 0.28f, 0.30f, 0.55f, 0},   /* Gruen */
    {0x0E7490, 0.080f, 0.15f, 0.62f, 0.45f, 0},   /* Petrol */
    {0x7C3AED, 0.110f, 0.88f, 0.28f, 0.50f, 1},   /* Violett */
    {0xC026D3, 0.070f, 0.92f, 0.78f, 0.42f, 1},   /* Magenta */
};
#define AMB_LOBES 4

/* Unten links bewusst dunkel halten (Seitenleiste, Hinweiszeile). */
#define AMB_CORNER_X 0.25f
#define AMB_CORNER_Y 0.80f
#define AMB_CORNER_KEEP 0.30f         /* nur 30 % des Leuchtens in dieser Ecke */

#define AMB_DRIFT_HZ 0.015f
#define AMB_DRIFT    0.025f           /* +-2,5 % der Bildschirmbreite, Ebenen gegenlaeufig */
#define AMB_VIGNETTE 0.22f
#define AMB_GRAIN    2                /* +- Stufen festes Rauschen */
