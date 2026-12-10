/*=============================================================================
    Name    : Font.c
    Purpose : Functions for loading and drawing fonts.

    Created 7/11/1997 by lmoloney
    Copyright Relic Entertainment, Inc.  All rights reserved.
=============================================================================*/

#include <stdlib.h>
#include "glinc.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "Memory.h"
#include "File.h"
#include "Debug.h"
#include "utility.h"
#include "render.h"
#include "font.h"
#include "prim2d.h"
#include "FontReg.h"
#include "main.h"
#include "texreg.h"
#include "Twiddle.h"
#include "rlpart.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif


/*=============================================================================
    Defines:
=============================================================================*/

//spacing between characters within a glfont page
#define GLFONT_Y_SPACING     4
#define GLFONT_X_SPACING     4

#ifdef _MACOSX_FIX_MISC
    // requires tga.h or equivalent
    #define GLFONT_OUTPUT_TARGAS 0
#else
    //output targas for the glfont pages if !0
    #define GLFONT_OUTPUT_TARGAS 0
#endif

/*=============================================================================
    Data:
=============================================================================*/

udword fontRedBrightFactor =    FONT_RedBrightFactor;
udword fontGreenBrightFactor =  FONT_GreenBrightFactor;
udword fontBlueBrightFactor =   FONT_BlueBrightFactor;

//current font
fontheader *fontCurrentFont = NULL;
fonthandle  fontCurrent=0;

FontShadowType fontCurrentShadowType = FS_NONE;
color fontCurrentShadowColor;


/*=============================================================================
    Functions:
=============================================================================*/

/*-----------------------------------------------------------------------------
    Name        : fontIndexToBitPlaneUpsideDown
    Description : Convert an index-color image to an upside-down bit plane (1-bit image)
    Inputs      : dest - destination buffer to recieve buffer.
                    Must be of size (width + 7) / 8 * height.
                  source - source buffer of color indeces for creating bit plane
                  width,height - size of source buffer
                  colorKey - index of value to be 0 in bit plane.  All other
                    values will create 1.
    Outputs     : Converts source to a 1-bit image in dest
    Return      : void
----------------------------------------------------------------------------*/
void fontIndexToBitPlaneUpsideDown(ubyte *dest, ubyte *source, sdword width, sdword height, ubyte colorKey)
{
    sdword x, y;
    ubyte *pDest;

    for (y = 0; y < height; y++)
    {                                                       //for all rows
        pDest = dest + (height - 1 - y) * (width + 7);      //create pointer to current line
        for (x = 0; x < width; x++, source++)
        {                                                   //for all columns
            if (*source == colorKey)
            {                                               //if key color
                pDest[x] = 0;
            }
            else
            {
                pDest[x] = 255;
            }
        }
    }
}

void fontCharacterCreate(sdword x, sdword y, sdword width, sdword height, ubyte *source, ubyte *dest, sdword sourceWidth, sdword sourceHeight, bool32 antialias)
{
    sdword line;

    memset(dest, 0, width * height);
    for (line = 0; line < height; line++)
    {
        memcpy(dest + ((height-1) - line) * width, source + (y + line) * sourceWidth + x, width);
    }

    if (!antialias)
    {
        ubyte* dp;
        sdword i;

        for (line = 0; line < height; line++)
        {
            dp = dest + width * line;

            for (i = 0; i < width; i++, dp++)
            {
                *dp = (ubyte)((*dp < 6) ? 0 : 15);
            }
        }
    }
}

/*-----------------------------------------------------------------------------
    Name        : glfontCopyChar
    Description : copy an 8bit region of a font image -> 32bit (RGBA)
    Inputs      : dest - destination RGBA image
                  du, dv - upper left coordinates in destination image
                  src - source 8bit image
                  su, sv - upper left coordinates in source image
                  width, height - dimensions of region to copy
                  dPitch, sPitch - pitch of dest, src buffers
    Outputs     : dest region has src region blitted into it
    Return      :
----------------------------------------------------------------------------*/
static void glfontCopyChar(color* dest, sdword du, sdword dv,
                           ubyte* src,  sdword su, sdword sv,
                           sdword width, sdword height,
                           sdword dPitch, sdword sPitch)
{
    sdword y, x;
    color* dp;
    ubyte* sp;

    for (y = 0; y < height; y++)
    {
        dp = (color*)((ubyte*)dest + dPitch*(y+dv) + 4*du);
        sp = src + sPitch*(y+sv) + su;
        for (x = 0; x < width; x++)
        {
            dp[x] = colRGBA(255,255,255, sp[x] * 16);
        }
    }
}

/*-----------------------------------------------------------------------------
    Name        : glfontPackOntoPage
    Description : attempt to pack a font's characters onto a GL font page.  can
                  fail, in which case page dimensions should be adjusted
    Inputs      : header - fontheader type to convert from
                  glfont - fresh GL font type
                  page - the GL font page the characters are going onto
                  usedHeight - output for bottom of used space
                  lastChar - output for last character packed
    Outputs     : on success, usedHeight will contain height of used space.
                  on failure, usedHeight will contain -1
    Return      : new page on success, partial page on failure
----------------------------------------------------------------------------*/
color* glfontPackOntoPage(fontheader* header, glfontheader* glfont, glfontpage* page, sdword* usedHeight, sdword* lastChar)
{
    sdword index;
    charheader* character;
    glfontcharacter* glchar;
    sdword xIndex, yIndex;
    color* data;
    static sdword charIndex;

    if (header == NULL)
    {
        //reset starting character index
        charIndex = (lastChar == NULL) ? 0 : *lastChar;
        return NULL;
    }

    //allocate temporary memory
    data = (color*)memAlloc(sizeof(color) * page->width * page->height, "temp glfont page", NonVolatile);
    memset(data, 0, sizeof(color) * page->width * page->height);

    //set indices to upperleft
    xIndex = 0;
    yIndex = 0;

    //create texture from individual character bitmaps
    for (index = charIndex; index < 256; index++)
    {
        if (header->character[index] != NULL)
        {
            //get character pointer
            character = (charheader*)header->character[index];

            //create the GL character

            glchar = &glfont->character[index];
            glchar->page = page;
            if ((xIndex + character->width) >= page->width)
            {
                //eol, advance in y
                xIndex = 0;
                yIndex += header->imageHeight + GLFONT_Y_SPACING;
                if ((yIndex + header->imageHeight) >= page->height)
                {
                    //out of space, return NULL
                    if (usedHeight != NULL)
                    {
                        *usedHeight = -1;
                    }
                    if (lastChar != NULL)
                    {
                        *lastChar = index;
                    }
                    return data;
                }
            }

            //create character
            glchar->u = xIndex;
            glchar->v = yIndex;

            //copy character data
            glfontCopyChar(data, glchar->u, glchar->v,
                           character->bitmap, 0, 0,
                           character->width, character->height,
                           4*page->width, character->width);

            //update x location on font page
            xIndex += character->width + GLFONT_X_SPACING;
        }
    }

    if (usedHeight != NULL)
    {
        *usedHeight = yIndex + header->imageHeight;
    }
    if (lastChar != NULL)
    {
        *lastChar = index;
    }
    return data;
}

#if GLFONT_OUTPUT_TARGAS
#include "tga.h"
static void glfontReverse(ubyte* surf, sdword height, sdword pitch)
{
    ubyte  line[4*256];
    sdword y, top, bot;

    for (y = 0; y < (height/2); y++)
    {
        top = y;
        bot = (height - 1) - y;

        memcpy(line, surf + pitch*top, pitch);
        memcpy(surf + pitch*top, surf + pitch*bot, pitch);
        memcpy(surf + pitch*bot, line, pitch);
    }
}
static void glfontWritePage(fontheader* header, sdword nPage, glfontpage* page, color* data)
{
    char filename[32];

    glfontReverse((ubyte*)data, page->height, 4*page->width);
    sprintf(filename, "font%08X_%d.tga", (udword)header, nPage);

    //note: write must calc alphablend of fontdata
    tgaHeaderWriteRGB(filename, NULL, page->width, page->height);
    tgaBodyWriteRGB(data, page->width, page->height);
    tgaWriteClose();
}
#endif //GLFONT_OUTPUT_TARGAS

/*-----------------------------------------------------------------------------
    Name        : glfontCreate
    Description : create the GL rep of a font (texture pages for entire font)
    Inputs      : header - fontheader type to convert from
                  newHeader - fontheader type in progress of conversion
    Outputs     :
    Return      : a fresh glfontheader, fully loaded
----------------------------------------------------------------------------*/
glfontheader* glfontCreate(fontheader* header, fontheader* newHeader)
{
    glfontheader* glfont;
    sdword index;
    glfontpage* page;
    sdword dims[4] = {64, 128, 256, 0};
    sdword usedHeight, lastChar, lastPageChar;
    color* data;
    GLuint handle;

    if (header == NULL)  // no header to convert from => recreate font
    {
        glfont = (glfontheader*)newHeader->glFont;
    }
    else
    {
        glfont = memAlloc(sizeof(glfontheader), "glfont", NonVolatile);
        memset(glfont, 0, sizeof(glfontheader));
    }

    lastPageChar = 0;

    for (glfont->numPages = 1;;)
    {
    PACK_PAGE:
        //reset starting character index
        glfontPackOntoPage(NULL, NULL, NULL, NULL, &lastPageChar);
        page = &glfont->page[glfont->numPages - 1];

        for (index = 0;; index++)
        {
            if (dims[index] == 0)
            {
                //failure, pack at largest size then create new page
                page->width  = 256;
                page->height = 256;
                data = glfontPackOntoPage(newHeader, glfont, page, &usedHeight, &lastChar);
#if FONT_VERBOSE_LEVEL >=1
                dbgMessagef("%s: %d pages [w x h = %d x %d]",
                            __func__, glfont->numPages, page->width, page->height);
#endif

                //update starting character index
                lastPageChar = lastChar;

                //create the GL font page
                glGenTextures(1, &handle);
                page->glhandle = handle;
                glBindTexture(GL_TEXTURE_2D, handle);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA,
                             page->width, page->height,
                             0, GL_RGBA, GL_UNSIGNED_BYTE,
                             data);
#if GLFONT_OUTPUT_TARGAS
                if (header != NULL)
                {
                    glfontWritePage(header, glfont->numPages, page, data);
                }
#endif

                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                memFree(data);

                glfont->numPages++;
                goto PACK_PAGE;
            }

            page->width  = dims[index];
            page->height = dims[index];

            //attempt to pack onto page
            data = glfontPackOntoPage(newHeader, glfont, page, &usedHeight, &lastChar);
            if (usedHeight == -1)
            {
                //failure, repack at larger dim

                //reset starting character index
                glfontPackOntoPage(NULL, NULL, NULL, NULL, &lastPageChar);
                memFree(data);
            }
            else
            {
                //success

                page->height = bitHighExponent2(usedHeight);

#if FONT_VERBOSE_LEVEL >=1
                dbgMessagef("%s: %d pages [w x h = %d x %d]",
                            __func__, glfont->numPages, page->width, page->height);
#endif

                //create the GL font page
                glGenTextures(1, &handle);
                page->glhandle = handle;
                glBindTexture(GL_TEXTURE_2D, handle);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA,
                             page->width, page->height,
                             0, GL_RGBA, GL_UNSIGNED_BYTE,
                             data);
#if GLFONT_OUTPUT_TARGAS
                if (header != NULL)
                {
                    glfontWritePage(header, glfont->numPages, page, data);
                }
#endif
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                memFree(data);

                goto PACK_DONE;
            }
        }
    }

PACK_DONE:

    //1 / page.dims
    for (index = 0; index < glfont->numPages; index++)
    {
        glfont->page[index].oneOverWidth  = 1.0f / (real32)glfont->page[index].width;
        glfont->page[index].oneOverHeight = 1.0f / (real32)glfont->page[index].height;
    }

    return glfont;
}

/*-----------------------------------------------------------------------------
    Name        : glfontRecreate
    Description : recreate the GL font pages for the given font
    Inputs      : newHeader - fontheader type for the font
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void glfontRecreate(fontheader* newHeader)
{
    glfontCreate(NULL, newHeader);
}

/*-----------------------------------------------------------------------------
    Name        : glfontDiscard
    Description : free all texobjs in a font, but no memFree of the glfontheader
    Inputs      : glfont - the GL font to work with
    Outputs     :
    Return      :
----------------------------------------------------------------------------*/
void glfontDiscard(glfontheader* glfont)
{
    sdword index;
    glfontpage* page;

    for (index = 0; index < glfont->numPages; index++)
    {
        page = &glfont->page[index];
        if (page->glhandle != 0)
        {
            glDeleteTextures(1, (GLuint*)&page->glhandle);
            page->glhandle = 0;
        }
    }
}

static GLuint lastGLHandle;

/*-----------------------------------------------------------------------------
    Name        : glfontDisplayCharacter
    Description : display a single character from a GL font
    Inputs      : font - the font
                  ch - the character
                  x, y - location in screenspace
                  c - colour to display the font with
    Outputs     :
    Return      : TRUE or FALSE
----------------------------------------------------------------------------*/
bool32 glfontDisplayCharacter(fontheader* font, char ch, sdword x, sdword y, color c)
{
#define VERT(S,T,X,Y) \
    glTexCoord2f((real32)(S), (real32)(T)); \
    glVertex2f(primScreenToGLX(X), primScreenToGLY(Y));

    glfontheader* glfont;
    sdword charIndex;
    glfontcharacter* character;
    charheader* fcharacter;
    glfontpage* page;
    real32 sBegin, sEnd;
    real32 tBegin, tEnd;
    real32 xFrac, yFrac;

    glfont = (glfontheader*)font->glFont;
    dbgAssertOrIgnore(glfont != NULL);

    charIndex = (sdword)((ubyte)ch);
    fcharacter = font->character[charIndex];
    character = &glfont->character[charIndex];
    page = character->page;
    if (page == NULL)
    {
        //no page, no character
        return FALSE;
    }

    //texture coordinates in font page
    sBegin = (real32)character->u * page->oneOverWidth;
    sEnd   = (real32)(character->u + fcharacter->width) * page->oneOverWidth;
    tBegin = (real32)character->v * page->oneOverHeight;
    tEnd   = (real32)(character->v + fcharacter->height) * page->oneOverHeight;

    //only switch textures if new page differs from last
    if (lastGLHandle != page->glhandle)
    {
        glBindTexture(GL_TEXTURE_2D, page->glhandle);
    }
    primColor3ub(colRed(c), colGreen(c), colBlue(c));
    glBegin(GL_TRIANGLE_STRIP);

    VERT(sBegin, tEnd,
         x + fcharacter->offsetX,
         y + fcharacter->offsetY);
    VERT(sBegin, tBegin,
         x + fcharacter->offsetX,
         y + fcharacter->offsetY + fcharacter->height);
    VERT(sEnd, tEnd,
         x + fcharacter->offsetX + fcharacter->width,
         y + fcharacter->offsetY);
    VERT(sEnd, tBegin,
         x + fcharacter->offsetX + fcharacter->width,
         y + fcharacter->offsetY + fcharacter->height);

    glEnd();

    //set last used texobj
    lastGLHandle = page->glhandle;

    return TRUE;
#undef VERT
}

/*-----------------------------------------------------------------------------
    Render layer (3B stage D-5): a string's glyphs go into the particle queue (rlpart.c)
    when rlPart2DBegin allows: the same quads (the strip's two triangles), texture
    coordinates and colours as glfontDisplayCharacter, one run per font page. Within a
    deferred pass (render.c) consecutive strings go in a few native draws.
-----------------------------------------------------------------------------*/
#define GLFONT_QUEUE_GLYPHS     128

static real32 gfqXY[GLFONT_QUEUE_GLYPHS * 6][2];
static real32 gfqUV[GLFONT_QUEUE_GLYPHS * 6][2];
static ubyte gfqColor[GLFONT_QUEUE_GLYPHS * 6][4];
static sdword gfqN;                     // vertices
static GLuint gfqPage;                  // font page of the queued glyphs

static void glfontQueueFlush(void)
{
    if (gfqN > 0)
    {
        rlPart2DTexture(gfqPage);
        rlPart2DAdd(GL_TRIANGLES, (const real32 (*)[2])gfqXY, (const ubyte (*)[4])gfqColor,
                    (const real32 (*)[2])gfqUV, gfqN, 0.0f);
        gfqN = 0;
    }
}

// glfontDisplayCharacter into the queue (alpha as primColor3ub sets it)
static bool32 glfontQueueCharacter(fontheader* font, char ch, sdword x, sdword y, color c, ubyte alpha)
{
    static const int order[6] = { 0, 1, 2, 2, 1, 3 };  // the strip's triangles
    glfontheader* glfont = (glfontheader*)font->glFont;
    sdword charIndex = (sdword)((ubyte)ch), i;
    charheader* fcharacter = font->character[charIndex];
    glfontcharacter* character = &glfont->character[charIndex];
    glfontpage* page = character->page;
    real32 sBegin, sEnd, tBegin, tEnd, vx[4], vy[4], vs[4], vt[4];

    if (page == NULL)
    {
        return FALSE;
    }
    sBegin = (real32)character->u * page->oneOverWidth;
    sEnd   = (real32)(character->u + fcharacter->width) * page->oneOverWidth;
    tBegin = (real32)character->v * page->oneOverHeight;
    tEnd   = (real32)(character->v + fcharacter->height) * page->oneOverHeight;
    if (page->glhandle != gfqPage || gfqN + 6 > GLFONT_QUEUE_GLYPHS * 6)
    {
        glfontQueueFlush();
        gfqPage = page->glhandle;
    }
    vs[0] = sBegin; vt[0] = tEnd;
    vx[0] = primScreenToGLX(x + fcharacter->offsetX);
    vy[0] = primScreenToGLY(y + fcharacter->offsetY);
    vs[1] = sBegin; vt[1] = tBegin;
    vx[1] = primScreenToGLX(x + fcharacter->offsetX);
    vy[1] = primScreenToGLY(y + fcharacter->offsetY + fcharacter->height);
    vs[2] = sEnd; vt[2] = tEnd;
    vx[2] = primScreenToGLX(x + fcharacter->offsetX + fcharacter->width);
    vy[2] = primScreenToGLY(y + fcharacter->offsetY);
    vs[3] = sEnd; vt[3] = tBegin;
    vx[3] = primScreenToGLX(x + fcharacter->offsetX + fcharacter->width);
    vy[3] = primScreenToGLY(y + fcharacter->offsetY + fcharacter->height);
    for (i = 0; i < 6; i++, gfqN++)
    {
        const int k = order[i];
        gfqXY[gfqN][0] = vx[k];
        gfqXY[gfqN][1] = vy[k];
        gfqUV[gfqN][0] = vs[k];
        gfqUV[gfqN][1] = vt[k];
        gfqColor[gfqN][0] = colRed(c);
        gfqColor[gfqN][1] = colGreen(c);
        gfqColor[gfqN][2] = colBlue(c);
        gfqColor[gfqN][3] = alpha;
    }
    lastGLHandle = page->glhandle;
#ifdef HW_ENABLE_XR
    xrPerfCount(XRCOUNT_GLYPHS, 1);
#endif
    return TRUE;
}

/*-----------------------------------------------------------------------------
    Name        : glfontDisplayString
    Description : display a string of characters from a GL font
    Inputs      : font - the font
                  string - the string to display
                  x, y - screenspace location to display at
                  c - colour
    Outputs     :
    Return      : TRUE or FALSE (success or failure)
----------------------------------------------------------------------------*/
bool32 glfontDisplayString(fontheader* font, char* string, sdword x, sdword y, color c)
{
    char* charp;
    glfontheader* glfont;
    glfontcharacter* character;
    charheader* fcharacter;
    sdword sx, sy;
    bool32 texOn, blendOn, alphatestOn;
    bool32 rval;
    sdword brights[3];
    color bright, colour;
    bool32 queued = FALSE;
    color lastColour = 0;

    glfont = (glfontheader*)font->glFont;

    //is there actually a font to display ?
    if (glfont == NULL || glfont->numPages == 0)
    {
        return FALSE;
    }

    //highlighted font colour
    brights[0] = colRed(c) * fontRedBrightFactor / 256;
    brights[1] = colGreen(c) * fontGreenBrightFactor / 256;
    brights[2] = colBlue(c) * fontBlueBrightFactor / 256;
    //clamp
    if (brights[0] > 255) brights[0] = 255;
    if (brights[1] > 255) brights[1] = 255;
    if (brights[2] > 255) brights[2] = 255;
    //set bright color
    bright = colRGB(brights[0], brights[1], brights[2]);

    //set up GL state
    trClearCurrent();
    lastGLHandle = 0;
    texOn = rndTextureEnable(TRUE);
    blendOn = (bool32)glIsEnabled(GL_BLEND);
    alphatestOn = (bool32)glIsEnabled(GL_ALPHA_TEST);
    if (!blendOn) glEnable(GL_BLEND);
    if (alphatestOn) glDisable(GL_ALPHA_TEST);
    rndAdditiveBlends(FALSE);
    glShadeModel(GL_FLAT);
    rndTextureEnvironment(RTE_Modulate);

    {   // the render layer's queue: the state with the first glyph's page bound (as drawing it would)
        for (charp = string; *charp != '\0'; charp++)
        {
            if (glfont->character[(ubyte)*charp].page != NULL)
            {
                break;
            }
        }
        if (*charp != '\0' && rlPart2DOn())
        {
            glBindTexture(GL_TEXTURE_2D, glfont->character[(ubyte)*charp].page->glhandle);
            queued = rlPart2DBegin();
            gfqN = 0;
            gfqPage = glfont->character[(ubyte)*charp].page->glhandle;
        }
    }

    //initial screen location
    sx = x;
    sy = y;

    rval = TRUE;

    for (charp = string; *charp != '\0'; charp++)
    {
        character = &glfont->character[(ubyte)*charp];
        if (character->page == NULL)
        {
            //this character doesn't exist
            sx += fontCurrentFont->spacing;
            continue;
        }
        //test for highlight escape sequence
        if (*charp == '&')
        {
            charp++;    //advance to next character
            if (*charp == '\0')
            {
                //eos
                break;
            }
            character = &glfont->character[(ubyte)*charp];
            if (*charp == '&')
            {
                //must escape & to get an &
                colour = c;
            }
            else
            {
                //highlight colour
                colour = bright;
            }
        }
        else
        {
            //normal colour
            colour = c;
        }
        fcharacter = font->character[(ubyte)*charp];
        //display the character
        if (queued)
        {
            if (glfontQueueCharacter(font, *charp, sx, sy, colour,
                                     (ubyte)(primAlphaScale == 255 ? 255 : primAlphaScale)))
            {
                lastColour = colour;
            }
        }
        else
        {
#ifdef HW_ENABLE_XR
            xrPerfCount(XRCOUNT_GLYPHS_OLD, 1);
#endif
            (void)glfontDisplayCharacter(font, *charp, sx, sy, colour);
        }
        //advance screen location
        sx += fcharacter->width + fontCurrentFont->spacing;
    }

    if (queued)
    {   // queued; the state drawing them would leave: the last page bound, the last colour
        glfontQueueFlush();
        rlPartEnd();
        if (lastGLHandle != 0)
        {
            glBindTexture(GL_TEXTURE_2D, lastGLHandle);
            primColor3ub(colRed(lastColour), colGreen(lastColour), colBlue(lastColour));
        }
    }

    //reset state
    rndTextureEnable(texOn);
    if (!blendOn) glDisable(GL_BLEND);
    if (alphatestOn) glEnable(GL_ALPHA_TEST);

    return rval;
}


#ifdef HW_PTR_64
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4302)
#endif
// TODO(#116): These legacy 32-bit asset files store byte offsets in fields
// that runtime structs model as pointers. Keep the offsets as 32-bit integers
// and resolve them at use time instead of widening them through pointer casts.
sdword fontLoadAndConvertTo64Bit(char *fileName, void** loadAddress)
{
    int i;
    int j;
    int offset;

    fontfileheader_disk *oldfontfileheader = NULL;
    fontfileheader *newfontfileheader = NULL;

    fontheader_disk *oldfontheader = NULL;
    fontheader *newfontheader = NULL;

    charheader_disk *oldcharheader = NULL;
    charheader *newcharheader = NULL;

    int fontfileheaderdiff;
    int fontheaderdiff;
    int charheaderdiff;

    sdword no_of_chars = 0;

    void * oldrootptr = NULL;
    void * newrootptr = NULL;

    void * oldptr = NULL;
    void * newptr = NULL;

    int oldlength;
    int newlength;

    fontfileheaderdiff = sizeof(fontfileheader) - sizeof(fontfileheader_disk);
    fontheaderdiff = sizeof(fontheader) - sizeof(fontheader_disk);
    charheaderdiff = sizeof(charheader) - sizeof(charheader_disk);

    offset = fontheaderdiff + 256 * charheaderdiff;

    oldlength = fileLoadAlloc(fileName, (void **)&oldrootptr, NonVolatile);

    oldfontfileheader = oldptr = oldrootptr;

    newfontfileheader = newptr = newrootptr = memAlloc(2 * oldlength, "font 64bit conversion", 0);
    memset(newrootptr, 0,2*oldlength);

    strncpy(newfontfileheader->identification, oldfontfileheader->identification, 8);
    newfontfileheader->version = oldfontfileheader->version;
    newfontfileheader->flags = oldfontfileheader->flags;

    oldfontheader = &oldfontfileheader->header;
    newfontheader = &newfontfileheader->header;

    no_of_chars = newfontheader->nCharacters = oldfontheader->nCharacters;
    newfontheader->spacing = oldfontheader->spacing;
    newfontheader->fullHeight = oldfontheader->fullHeight;
    newfontheader->baseLine = oldfontheader->baseLine;
    if (oldfontheader->name != 0){
      newfontheader->name = (char *)((Uint64)oldfontheader->name +  fontfileheaderdiff);
    }
    newfontheader->imageWidth = oldfontheader->imageWidth;
    newfontheader->imageHeight = oldfontheader->imageHeight;
    newfontheader->nColors = oldfontheader->nColors;
    newfontheader->palette = (color *)((Uint64)oldfontheader->palette +  fontfileheaderdiff);
    newfontheader->image = (ubyte *)((Uint64)oldfontheader->image +  fontfileheaderdiff);
    newfontheader->glFont = (void *)((Uint64)oldfontheader->glFont +  fontfileheaderdiff);
    memcpy(newfontheader->reserved, newfontheader->reserved, 12);
    for (j=0; j<256; j++)
    {
      if (oldfontheader->character_disk[j] != 0){
        newfontheader->character[j] = (charheader *)((Uint64)oldfontheader->character_disk[j] +  fontfileheaderdiff);
      }
    }

    memcpy((ubyte *)newrootptr + sizeof(fontfileheader), (ubyte *)oldrootptr + sizeof(fontfileheader_disk), oldlength - sizeof(fontfileheader_disk));

    newlength = oldlength + fontfileheaderdiff;

    memFree(oldrootptr);

    *loadAddress = newrootptr;
    return newlength;
}
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif


/*-----------------------------------------------------------------------------
    Name        : fontLoad
    Description : Load in a font.
    Inputs      : fileName - name of font file
    Outputs     : allocates memory for font
    Return      : handle to font
----------------------------------------------------------------------------*/
fontheader *fontLoad(char *fileName)
{
    fontfileheader *fileHeader;
    fontheader *header, *newHeader;
    sdword length, index;
    sdword iCharacter;
    charheader *pCharacter;
    charfileheader *pFileCharacter;
    sdword sizeTotal, size, sizeUsed;
    ubyte *bitmapBase;
    bool32 antialias;

    antialias = TRUE;

#ifdef HW_PTR_64
    length = fontLoadAndConvertTo64Bit(fileName, (void **)(&fileHeader));
#else
    length = fileLoadAlloc(fileName, (void **)(&fileHeader), NonVolatile);
#endif


#if FONT_ERROR_CHECKING
    if (strcmp(fileHeader->identification, FONT_Identification))
    {                                                       //if wrong header
        dbgFatalf(DBG_Loc, "fontLoad: Invalid header '%s' in file '%s'", fileHeader->identification, fileName);
    }
    if (fileHeader->version != FONT_Version)
    {                                                       //if wrong version
        dbgFatalf(DBG_Loc, "fontLoad: expected version 0x%x, found version 0x%x", FONT_Version, fileHeader->version);
    }
#endif
    header = &fileHeader->header;
	dbgAssertOrIgnore(fileHeader->flags == 0);  //!!! don't yet support color or anti-aliased fonts


#if FONT_VERBOSE_LEVEL >= 2
    dbgMessagef("fontLoad: loaded %d bytes and %d characters from file '%s'", length, header->nCharacters, fileName);
#endif

    header->image += (memsize)fileHeader;                    //fix-up image pointer

    header->reserved[0] = (ubyte)antialias;

    //compute size required for 8-bit images of each character
    sizeTotal = 0;
    for (index = iCharacter = 0; index < 256; index++)
    {                                                       //for all possible characters

        if (header->character[index] != NULL)
        {
		header->character[index] = (charheader *)((memsize)fileHeader + (ubyte *)header->character[index]);

            pFileCharacter = (charfileheader *)header->character[index];//get reference to data loaded from disk
            size = (pFileCharacter->width - pFileCharacter->offsetX) *
                   (pFileCharacter->height - pFileCharacter->offsetY);
            sizeTotal += size;
        }
    }
    //allocate data for new header, character indices and 8-bit bitmaps
    newHeader = memAlloc(fontHeaderSize(header->nCharacters) +
                         header->nCharacters * sizeof(charheader) +
                         sizeTotal,
                         "Font header", NonVolatile);

    *newHeader = *header;                                   //duplicate the header
    pCharacter = (charheader *)((ubyte *)newHeader +
                 fontHeaderSize(header->nCharacters));
    bitmapBase = (ubyte *)pCharacter + header->nCharacters * sizeof(charheader);
    sizeUsed = 0;
    for (index = iCharacter = 0; index < 256; index++)
    {                                                       //for all possible characters
        if (header->character[index] != NULL)
        {
            newHeader->character[index] = pCharacter;       //set character * for this character
            pFileCharacter = (charfileheader *)header->character[index];//get reference to data loaded from disk


            pCharacter->width   = pFileCharacter->width;      //duplicate attributes
            pCharacter->height  = pFileCharacter->height;
            pCharacter->offsetX = pFileCharacter->offsetX;
            pCharacter->offsetY = pFileCharacter->offsetY;
            pCharacter->bitmap  = bitmapBase + sizeUsed;
            fontCharacterCreate(pFileCharacter->u + pFileCharacter->offsetX,//create an 8-bit character map
                                pFileCharacter->v + pFileCharacter->offsetY,
                                pFileCharacter->width - pFileCharacter->offsetX,
                                pFileCharacter->height - pFileCharacter->offsetY,
                                header->image, pCharacter->bitmap,
                                header->imageWidth, header->imageHeight,
                                antialias);
            iCharacter++;                                   //increment character index and pointer
            pCharacter++;
            size = (pFileCharacter->width - pFileCharacter->offsetX) *
                   (pFileCharacter->height - pFileCharacter->offsetY);
            sizeUsed += size;

            dbgAssertOrIgnore(sizeUsed <= sizeTotal);                //make sure not too much RAM used
            dbgAssertOrIgnore(iCharacter <= header->nCharacters);    //make sure not too many characters
        }
    }

    newHeader->glFont = (void*)glfontCreate(&fileHeader->header, newHeader);

    memFree(fileHeader);
    return(newHeader);
}

/*-----------------------------------------------------------------------------
    Name        : fontDiscardGL
    Description : discard (free) a font's GL texture handles
    Inputs      : font - font to free
    Outputs     : frees all texture names associated with font
    Return      :
----------------------------------------------------------------------------*/
void fontDiscardGL(fontheader* font)
{
    sdword i;

    for (i = 0; i < 256; i++)
    {
        if (font->glFont != NULL)
        {
            glfontDiscard((glfontheader*)font->glFont);
        }
    }
}

/*-----------------------------------------------------------------------------
    Name        : fontDiscard
    Description : Discard (free) a font
    Inputs      : font - handle of font to free
    Outputs     : Frees all memory associated with font
    Return      : void
----------------------------------------------------------------------------*/
void fontDiscard(fonthandle font)
{
#if FONT_VERBOSE_LEVEL >= 2
    dbgMessagef("fontDiscard: Freeing font 0x%x", font);
#endif
    fontDiscardGL(frFontRegistry[font].fontdat);
    if (frFontRegistry[font].fontdat->glFont != NULL)
    {
        glfontDiscard((glfontheader*)frFontRegistry[font].fontdat->glFont);
        memFree(frFontRegistry[font].fontdat->glFont);
    }
    memFree(frFontRegistry[font].fontdat);  //!!! is this enough???
}

/*-----------------------------------------------------------------------------
    Name        : fontMakeCurrent
    Description : Select font for future drawing operations.
    Inputs      : font - handle of font to make current
    Outputs     : copies font to fontCurrentFont
    Return      :
----------------------------------------------------------------------------*/
fonthandle fontMakeCurrent(fonthandle font)
{
    fonthandle old;
    old = fontCurrent;
    fontCurrent = font;
    fontCurrentFont = frFontRegistry[font].fontdat;
    return(old);
}

/*-----------------------------------------------------------------------------
    Name        : fontCurrentGet
    Description : Get handle of current font
    Inputs      : void
    Outputs     : none
    Return      : handle of current font
----------------------------------------------------------------------------*/
fonthandle fontCurrentGet(void)
{
    return(fontCurrent);
}

/*-----------------------------------------------------------------------------
    Name        : fontPrintCentreCentreRectangle
    Description : prints a text string totally centred using current font in rect
    Inputs      : rect, c, string
    Outputs     :
    Return      : OKAY
----------------------------------------------------------------------------*/
sdword fontPrintCentreCentreRectangle(rectangle *rect, color c, char *string)
{
    sdword x;
    sdword width = fontWidth(string);
    sdword y;
    sdword height = fontHeight(NULL);
    sdword rectwidth = rect->x1 - rect->x0;
    sdword rectheight = rect->y1 - rect->y0;

    if (width >= rectwidth)
    {
        x = rect->x0;
    }
    else
    {
        x = ((rectwidth - width) >> 1) + rect->x0;
    }

    if (height >= rectheight)
    {
        y = rect->y0;
    }
    else
    {
        y = ((rectheight - height) >> 1) + rect->y0;
    }

    return fontPrint(x,y,c,string);
}

/*-----------------------------------------------------------------------------
    Name        : fontPrintCentre
    Description : prints a text string using current font, centred
    Inputs      : y, c, string
    Outputs     :
    Return      : OKAY
----------------------------------------------------------------------------*/
sdword fontPrintCentre(sdword y, color c, char *string)
{
    sdword x;
    sdword width = fontWidth(string);

    if (width >= MAIN_WindowWidth)
    {
        x = 0;
    }
    else
    {
        x = (MAIN_WindowWidth - width) >> 1;
    }

    return fontPrint(x,y,c,string);
}

#define SHADOW_COLOR_ADJUST 2

/*-----------------------------------------------------------------------------
    Name        : fontPrint
    Description : Print a text string using current font
    Inputs      : x, y - location of top-left corner of font
                  c - color to draw text in
                  string - string to render
    Outputs     : Creates a quadrangle texture for each texture.
    Return      : OKAY
----------------------------------------------------------------------------*/
sdword fontPrint(sdword x, sdword y, color c, char *string)
{
    return fontPrintN(x, y, c, string, SDWORD_Max);
}

/*-----------------------------------------------------------------------------
//
//  set font shadow type for subsequent text output
//  (you may OR multiple shadow directions together)
//
----------------------------------------------------------------------------*/
/*-----------------------------------------------------------------------------
    Name        : fontShadowSet
    Description : Set current dropshadow properties
    Inputs      : s - shadow cardinal direction or FS_NONE for none
                  c - color to draw drop shadow in
    Outputs     :
    Return      : void
----------------------------------------------------------------------------*/
void fontShadowSet(FontShadowType s, color c)
{
    fontCurrentShadowType = s;
    fontCurrentShadowColor = c;
}

/*-----------------------------------------------------------------------------
//
//  returns current shadow type
//
----------------------------------------------------------------------------*/
FontShadowType fontShadowGet(void)
{
    return fontCurrentShadowType;
}

/*-----------------------------------------------------------------------------
    Name        : fontPrintN
    Description : Print a text string using current font
    Inputs      : x, y - location of top-left corner of font
                  c - color to draw text in
                  string - string to render
                  maxCharacters - max number of characters to print
    Outputs     : Creates a quadrangle texture for each texture.
    Return      : OKAY
----------------------------------------------------------------------------*/
sdword fontPrintN(sdword x, sdword y, color c, char *string, sdword maxCharacters)
{
    charheader *character;
    real32 imageWidth, imageHeight; //, clipHeight = 0.0f;
    sdword clip = 0;
    ubyte ch;
    udword brightRed, brightGreen, brightBlue;
    udword red, green, blue;
    sdword xOffset, yOffset;
    FontShadowType saveType;

    if (fontCurrentShadowType != FS_NONE)
    {
        // shadow the text as requested
        xOffset = yOffset = 0;
        switch (fontCurrentShadowType)
        {
            case FS_N :
                yOffset = -1;
                break;
            case FS_S :
                yOffset = 1;
                break;
            case FS_E :
                xOffset = 1;
                break;
            case FS_W :
                xOffset = -1;
                break;
            case FS_NE:
                yOffset = -1;
                xOffset = 1;
                break;
            case FS_NW:
                yOffset = -1;
                xOffset = -1;
                break;
            case FS_SE:
                yOffset = 1;
                xOffset = 1;
                break;
            case FS_SW:
                yOffset = 1;
                xOffset = -1;
                break;
			default:
				break;
        }
        saveType = fontCurrentShadowType;
        fontCurrentShadowType = FS_NONE;
        fontPrintN(x + xOffset, y + yOffset, fontCurrentShadowColor, string, SDWORD_Max);
        fontCurrentShadowType = saveType;
    }

    //display the GL font-page version if we "should" and "can"
    if (glfontDisplayString(fontCurrentFont, string, x, y, c))
    {
        return TRUE;
    }

#ifdef HW_ENABLE_GLES
    fprintf(stderr, "failed to display string: %s\n", string);
#else
#if FONT_MANUAL_CLIP
/*
    if (x <= (-MAIN_WindowWidth) || x >= MAIN_WindowWidth || y <= (-MAIN_WindowHeight) || y >= MAIN_WindowHeight)
    {                                                       //if coordinates not reasonable
        return(ERROR);
    }
*/
    if (y <= -fontCurrentFont->fullHeight)
    {
        return(ERROR);
    }
    if (MAIN_WindowHeight - y <= fontCurrentFont->fullHeight)
    {                                                       //if partly off bottom
        if (y >= MAIN_WindowHeight)
        {                                                   //if fully off bottom
            return(ERROR);
        }
/*
        else
        {
            clipHeight = (real32)(MAIN_WindowHeight - y);
            clip = MAIN_WindowHeight - y;
        }
*/
    }
#endif

    dbgAssertOrIgnore(fontCurrentFont != NULL);
    red = brightRed = colRed(c);
    green = brightGreen = colGreen(c);
    blue = brightBlue = colBlue(c);
    primColor3ub((ubyte)brightRed, (ubyte)brightGreen, (ubyte)brightBlue);
    brightRed = brightRed * fontRedBrightFactor / 256;
    if (brightRed > 255)
    {
        brightRed = 255;
    }
    brightGreen = brightGreen * fontGreenBrightFactor / 256;
    if (brightGreen > 255)
    {
        brightGreen = 255;
    }
    brightBlue = brightBlue * fontBlueBrightFactor / 256;
    if (brightBlue > 255)
    {
        brightBlue = 255;
    }

    imageWidth = (real32)fontCurrentFont->imageWidth;       //get floating-point image dimesions
    imageHeight = (real32)fontCurrentFont->imageHeight;
    while (*string && maxCharacters > 0)
    {                                                       //while not at end of string
#if FONT_ALL_CAPS
        ch = toupper(*string);
#else
        ch = *string;
#endif
        if (ch == '&')
        {
            string++;
#if FONT_ALL_CAPS
            ch = toupper(*string);
#else
            ch = *string;
#endif
            if (ch == 0)
            {
                break;
            }
            else if (ch != '&')
            {
                primColor3ub((ubyte)brightRed, (ubyte)brightGreen, (ubyte)brightBlue);
            }
        }
        else
        {
            primColor3ub((ubyte)red, (ubyte)green, (ubyte)blue);
        }
        character = fontCurrentFont->character[(ubyte)ch]; //get character header
        if (character == NULL)
        {                                                   //if character not supported
            x += fontCurrentFont->spacing;                  //put a space instead of a character
            string++;                                       //and character pointer
            maxCharacters--;
            continue;
        }
        if (x < 0)
        {                                                   //if off left
            goto noDraw;
        }
        if (x > MAIN_WindowWidth - character->width)
        {                                                   //if off right
            goto noDraw;
        }

#ifndef __EMSCRIPTEN__
        glRasterPos2f(primScreenToGLX(x + character->offsetX),
                      primScreenToGLY(y + fontCurrentFont->fullHeight + character->offsetY - clip));

        glDrawPixels(character->width, character->height - clip, GL_RGB8, GL_UNSIGNED_BYTE, character->bitmap);
#endif

noDraw:
        x += character->width + fontCurrentFont->spacing;   //update screen location
        string++;                                           //and character pointer
        maxCharacters--;
    }
#endif

    return(OKAY);
}

/*-----------------------------------------------------------------------------
    Name        : fontPrintf
    Description : Print a formatted text string using current font
    Inputs      : Same as font print except for format string and format params
    Outputs     :
    Return      : OKAY
----------------------------------------------------------------------------*/
sdword fontPrintf(sdword x, sdword y, color c, char *format, ...)
{
    char buffer[DBG_BufferLength];
    va_list argList;
    va_start(argList, format);                              //get first arg
    vsprintf(buffer, format, argList);                      //prepare output string
    va_end(argList);
    return(fontPrint(x, y, c, buffer));                     //actually print
}

/*-----------------------------------------------------------------------------
    Name        : fontWidthN
    Description : Get the width, in pixels of a string up to a maximum number of letters
    Inputs      : string - string to measure
                  maxCharacters - maximum number of characters
    Outputs     :
    Return      : Width in pixels of string.  This will be the same number of
                    pixels used if the string is printed.
----------------------------------------------------------------------------*/
sdword fontWidthN(char *string, sdword maxCharacters)
{
    charheader *character;
    ubyte ch;
    sdword width = 0;

    while (*string && maxCharacters > 0)
    {                                                       //while not at end of string or exceeding a number of characters
#if FONT_ALL_CAPS
        ch = toupper(*string);
#else
        ch = *string;
#endif
        if (ch == '&')
        {
            string++;
#if FONT_ALL_CAPS
            ch = toupper(*string);
#else
            ch = *string;
#endif
            if (ch == 0)
            {
                break;
            }
        }
//        dbgAssertOrIgnore((sdword)ch < fontCurrentFont->nCharacters);
        character = fontCurrentFont->character[(ubyte)ch];  //get character header
        if (character == NULL)
        {                                                   //if character not supported
            width += fontCurrentFont->spacing;              //put a space instead of a character
            string++;                                       //and character pointer
            maxCharacters--;
            continue;
        }
        width += character->width + fontCurrentFont->spacing;//update screen location
        string++;                                           //and character pointer
        maxCharacters--;
    }
    return(width);
}

/*-----------------------------------------------------------------------------
    Name        : fontWidth
    Description : Get the width, in pixels of a string
    Inputs      :

    Outputs     :
    Return      : Width in pixels of string.  This will be the same number of
                    pixels used if the string is printed.
----------------------------------------------------------------------------*/
sdword fontWidth(char *string)
{
    return(fontWidthN(string, SDWORD_Max));
}

/*-----------------------------------------------------------------------------
    Name        : fontWidthf
    Description : Width of a formatted string
    Inputs      :
    Outputs     :
    Return      : Windth, in pixels required to print this formatted string.
----------------------------------------------------------------------------*/
sdword fontWidthf(char *format, ...)
{
    char buffer[DBG_BufferLength];
    va_list argList;
    va_start(argList, format);                              //get first arg
    vsprintf(buffer, format, argList);                      //prepare output string
    va_end(argList);
    return(fontWidth(buffer));                              //actual width
}

/*-----------------------------------------------------------------------------
    Name        : fontHeight/fontHeightf
    Description : Height of a printed font (same regardless of string)
    Inputs      :
    Outputs     :
    Return      : Height of currently selected font.
----------------------------------------------------------------------------*/
sdword fontHeight(char *string)
{
    return(fontCurrentFont->fullHeight);
}
sdword fontHeightf(char *format, ...)
{
    return(fontCurrentFont->fullHeight);
}
