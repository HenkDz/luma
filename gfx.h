// Plain C drawing interface. gfx.cpp owns DirectWrite and a small anti-aliased rasterizer.
// Units are physical pixels. Colors are 0xAARRGGBB.
#ifndef LUMA_GFX_H
#define LUMA_GFX_H
#include <stdint.h>
#include <windows.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef uint32_t Ink;
typedef struct {
    float l, t, r, b;
} Box;
enum { TEXT_LEFT, TEXT_RIGHT, TEXT_CENTER };
enum { FACE_TEXT, FACE_DISPLAY, FACE_ICON, FACE_CODE, FACES };
typedef struct Picture Picture; // An off-screen surface drawn with the same calls.

int gfxStart(void);
void gfxStop(void);
// Fonts are cached by face, size and weight.
int gfxFont(int face, float size, int weight);

// Draw a w x h client area, but touch and present only the dirty part.
int gfxBegin(HDC dc, int w, int h, const RECT *dirty);
void gfxEnd(void);
// Redirect drawing into a picture until pictureEnd. The caller frees it.
int pictureBegin(int w, int h);
Picture *pictureEnd(void);
void pictureFree(Picture *p);
// Bilinear when scaled. from may be NULL for the whole picture.
void pictureDraw(const Picture *p, Box to, const Box *from, float opacity);

void gfxFill(Box b, Ink c);
void gfxRound(Box b, float radius, Ink c);
void gfxRoundFade(Box b, float radius, Ink top, Ink bottom);
// Like gfxRoundFade from left to right.
void gfxRoundSweep(Box b, float radius, Ink left, Ink right);
void gfxOutline(Box b, float radius, float width, Ink c);
void gfxShadow(Box b, float radius, float spread, Ink c);
void gfxDisc(float cx, float cy, float r, Ink c);
void gfxPolygon(const float *xy, int points, Ink c);
// Angles are fractions of a turn, clockwise from the top.
void gfxRing(float cx, float cy, float r, float width, float from, float to, Ink c);
// Vertical gradient through n stops, dithered so that dark skies do not band.
void gfxSky(Box b, const Ink *c, const float *at, int n);
// Radial light, strongest in the center and dithered.
void gfxGlow(float cx, float cy, float rx, float ry, Box clip, Ink c, float power);
// Fill below a skyline. tops holds one y per pixel column starting at b.l.
void gfxTerrain(Box b, const float *tops, Ink top, Ink bottom, float depth);

// Clips nest.
void gfxPushClip(Box b);
void gfxPopClip(void);

void gfxText(const WCHAR *s, int n, Box b, int font, Ink c, int align);
// Wraps and starts at the top of the box. Returns the height used.
float gfxWrap(const WCHAR *s, int n, Box b, int font, Ink c, int draw);
float gfxWidth(const WCHAR *s, int n, int font);
#ifdef __cplusplus
}
#endif
#endif
