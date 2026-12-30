/* Palette und Staerken des Hintergrundleuchtens. */
#pragma once

#define AMB_BASE   0x1B1612
#define AMB_LIFT   0.030f             /* leichter Schimmer in der Mitte */
#define AMB_LIFT_RGB 0x6B4A2A

/* Vier weiche Lichtflaechen: Farbe, Staerke, Mitte (0..1), Radius (Anteil der Bildbreite) */
typedef struct { unsigned rgb; float power, x, y, radius; int layer; } AmbientLobe;
static const AmbientLobe ambient_lobes[] = {
    {0xB07A3C, 0.150f, 0.00f, 0.36f, 0.42f, 0},   /* Bernstein links */
    {0xA8733A, 0.190f, 1.02f, 0.84f, 0.40f, 1},   /* Bernstein unten rechts */
    {0x9A5F42, 0.090f, 0.60f, 1.02f, 0.45f, 0},   /* Kupfer unten */
    {0x8A6236, 0.110f, 0.72f, 0.02f, 0.46f, 1},   /* Kopfzeile */
};
#define AMB_LOBES 4

#define AMB_DRIFT_HZ 0.015f
#define AMB_DRIFT    0.025f           /* +-2,5 % der Bildschirmbreite, Ebenen gegenlaeufig */
#define AMB_VIGNETTE 0.22f
#define AMB_GRAIN    2                /* +- Stufen festes Rauschen */
