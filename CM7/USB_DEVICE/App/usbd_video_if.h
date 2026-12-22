/* USB Video (UVC) interface - Stage 1: serves a static MJPEG test image.
 * Adapted from ST's usbd_video_if_template. */
#ifndef __USBD_VIDEO_IF_H
#define __USBD_VIDEO_IF_H

#ifdef __cplusplus
extern "C" {
#endif

#include "usbd_video.h"

/* The UVC class fops registered with the device in usb_device.c. */
extern USBD_VIDEO_ItfTypeDef USBD_VIDEO_fops;

#ifdef __cplusplus
}
#endif

#endif /* __USBD_VIDEO_IF_H */
