/* UVC Stage 2: capture the live TouchGFX framebuffer as a YUY2 video frame. */
#ifndef __UVC_CAPTURE_H
#define __UVC_CAPTURE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Read the framebuffer the LCD is currently showing, decimate to the UVC
   resolution, convert RGB888 -> YUY2 into the back buffer, and publish it.
   Call periodically (e.g. ~10 Hz) from a task. */
void UVC_Capture_Frame(void);

/* The most recently published YUY2 frame + its fixed size, for the UVC
   streaming callback. Safe to read at any time (never returns a half-written
   buffer; worst case is a one-frame tear). */
const uint8_t *UVC_Capture_GetFrame(void);
uint32_t       UVC_Capture_FrameSize(void);

#ifdef __cplusplus
}
#endif

#endif /* __UVC_CAPTURE_H */
