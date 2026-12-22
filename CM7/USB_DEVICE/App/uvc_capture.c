/* UVC Stage 2: live framebuffer -> YUY2 capture.
 *
 * Source : TouchGFX framebuffer in SDRAM, 800x480, RGB888 (3 bytes/pixel).
 * Output : UVC_WIDTH x UVC_HEIGHT (400x240) YUY2, 2 bytes/pixel.
 * Method : 2x decimation (take every other pixel/line) + RGB->YCbCr (BT.601),
 *          double-buffered so the USB streamer never reads a buffer being
 *          written (worst case: a one-frame tear, never a crash).
 */
#include "uvc_capture.h"
#include "usbd_video.h"          /* UVC_WIDTH, UVC_HEIGHT */
#include "stm32h7xx_hal.h"

/* ---- source framebuffer -------------------------------------------------- */
/* Verified against the live hardware (SWD memory dump + ffmpeg/PIL analysis):
   - The TouchGFX framebuffer symbol `frameBuf` lives at 0xD0119400, NOT
     0xD0000000 (that address is `videoRGBBuffer`, an unrelated video buffer).
   - LCD24bpp RGB888, 800x480 visible, but the row STRIDE is padded to 832px
     (2496 bytes), not 800px (2400). Reading at 2400 shears the image to noise.
   - Byte order in memory is B,G,R ascending (see FB_B/FB_G/FB_R below). */
#define SRC_W        800U
#define SRC_H        480U
#define SRC_BPP      3U                      /* RGB888 */
#define SRC_STRIDE   2496U                   /* 832px padded row pitch (verified) */
#define SRC_FB_BASE  0xD0119400U             /* TouchGFX frameBuf (single-buffered) */

/* ---- output -------------------------------------------------------------- */
#define OUT_W        UVC_WIDTH               /* 320 */
#define OUT_H        UVC_HEIGHT              /* 240 */
#define YUY2_SIZE    (OUT_W * OUT_H * 2U)    /* 153600 bytes */

/* Two YUY2 buffers in SDRAM, placed well past the TouchGFX framebuffers.
   NOTE: if the display corrupts, these may collide with TouchGFX's own SDRAM
   use - move them (SDRAM spans 0xD0000000..0xD2000000, 32 MB). */
/* Spaced 1 MB apart: an 800x480 YUY2 frame is 768 KB, so 256 KB would overlap. */
#define UVC_SDRAM_BUF0  ((uint8_t *)0xD0700000U)
#define UVC_SDRAM_BUF1  ((uint8_t *)0xD0800000U)   /* +1 MB (> YUY2_SIZE=768 KB) */

static uint8_t *volatile s_front = UVC_SDRAM_BUF0; /* published (read by streamer) */
static uint8_t          *s_back  = UVC_SDRAM_BUF1; /* being filled */

/* Framebuffer byte order for LTDC RGB888 is B,G,R in ascending address.
   If the webcam colours look swapped (red<->blue), flip FB_R and FB_B. */
#define FB_B 0
#define FB_G 1
#define FB_R 2

static inline uint8_t clamp8(int v)
{
  if (v < 0)   return 0U;
  if (v > 255) return 255U;
  return (uint8_t)v;
}

/* DIAGNOSTIC: 1 = generate a known moving grayscale gradient (no framebuffer or
   cache reads) to verify YUY2 streaming end-to-end. 0 = real framebuffer capture.
   Set back to 0 once the stream is confirmed. */
#define UVC_TEST_PATTERN 0

void UVC_Capture_Frame(void)
{
  uint8_t *dst = s_back;

#if UVC_TEST_PATTERN
  static uint32_t phase = 0U;
  phase += 4U;                                   /* make it visibly move */
  for (uint32_t y = 0U; y < OUT_H; y++)
  {
    for (uint32_t x = 0U; x < OUT_W; x += 2U)
    {
      uint8_t y0 = (uint8_t)((((x + phase))      * 255U / OUT_W) & 0xFFU);
      uint8_t y1 = (uint8_t)((((x + 1U + phase)) * 255U / OUT_W) & 0xFFU);
      dst[0] = y0; dst[1] = 128U; dst[2] = y1; dst[3] = 128U;   /* Y U Y V */
      dst += 4;
    }
  }
#else
  /* TouchGFX is single-buffered (setFrameBufferStartAddresses(frameBuf,0,0)),
     so the live framebuffer is always at the verified fixed address. The LTDC
     CFBAR register is not reliable here (its value depends on which init ran
     last), so we use the known frameBuf address directly. */
  const uint8_t *fb = (const uint8_t *)SRC_FB_BASE;

  /* The framebuffer is written by the CPU/DMA2D into cacheable SDRAM and cleaned
     back for the LTDC; invalidate before reading so we see the latest pixels. */
  SCB_InvalidateDCache_by_Addr((uint32_t *)fb, (int32_t)(SRC_STRIDE * SRC_H));

  /* Scale 800x480 -> OUT_W x OUT_H (nearest-neighbour). Horizontal is 2.5x,
     vertical 2x, so we compute source coordinates per output pixel instead of
     a fixed decimation step. Two output pixels per YUY2 macropixel. */
  for (uint32_t y = 0U; y < OUT_H; y++)
  {
    const uint8_t *srow = fb + ((y * SRC_H) / OUT_H) * SRC_STRIDE;

    for (uint32_t x = 0U; x < OUT_W; x += 2U)
    {
      const uint8_t *p0 = srow + (((x)      * SRC_W) / OUT_W) * SRC_BPP;
      const uint8_t *p1 = srow + (((x + 1U) * SRC_W) / OUT_W) * SRC_BPP;

      int r0 = p0[FB_R], g0 = p0[FB_G], b0 = p0[FB_B];
      int r1 = p1[FB_R], g1 = p1[FB_G], b1 = p1[FB_B];

      /* BT.601, fixed-point (coeffs * 256) */
      int y0 = (77 * r0 + 150 * g0 + 29 * b0) >> 8;
      int y1 = (77 * r1 + 150 * g1 + 29 * b1) >> 8;
      int u  = ((-43 * r0 - 85 * g0 + 128 * b0) >> 8) + 128;  /* Cb from px0 */
      int v  = ((128 * r0 - 107 * g0 - 21 * b0) >> 8) + 128;  /* Cr from px0 */

      dst[0] = clamp8(y0);
      dst[1] = clamp8(u);
      dst[2] = clamp8(y1);
      dst[3] = clamp8(v);
      dst += 4;
    }
  }
#endif /* UVC_TEST_PATTERN */

  /* Publish: swap front/back. Pointer store is atomic on Cortex-M7. */
  uint8_t *done = s_back;
  s_back  = s_front;
  s_front = done;
}

const uint8_t *UVC_Capture_GetFrame(void)
{
  return s_front;
}

uint32_t UVC_Capture_FrameSize(void)
{
  return YUY2_SIZE;
}
