/* USB Video (UVC) interface - Stage 2: streams live YUY2 frames.
 *
 * The frame bytes come from uvc_capture.c (the decimated TouchGFX framebuffer,
 * RGB888 -> YUY2). Each UVC frame is a fixed size (width*height*2). The packet
 * framing below follows ST's reference template; only the source is ours.
 */
#include "usbd_video_if.h"
#include "uvc_capture.h"

static int8_t VIDEO_Itf_Init(void);
static int8_t VIDEO_Itf_DeInit(void);
static int8_t VIDEO_Itf_Control(uint8_t cmd, uint8_t *pbuf, uint16_t length);
static int8_t VIDEO_Itf_Data(uint8_t **pbuf, uint16_t *psize, uint16_t *pcktidx);

USBD_VIDEO_ItfTypeDef USBD_VIDEO_fops =
{
  VIDEO_Itf_Init,
  VIDEO_Itf_DeInit,
  VIDEO_Itf_Control,
  VIDEO_Itf_Data,
};

static int8_t VIDEO_Itf_Init(void)
{
  return 0;
}

static int8_t VIDEO_Itf_DeInit(void)
{
  return 0;
}

static int8_t VIDEO_Itf_Control(uint8_t cmd, uint8_t *pbuf, uint16_t length)
{
  UNUSED(cmd);
  UNUSED(pbuf);
  UNUSED(length);
  return 0;
}

/* Hand the class the next packet of the current frame. Payload per packet is
   UVC_PACKET_SIZE minus the 2-byte UVC payload header. At the start of each
   frame (packet_index == 0) we latch the latest published YUY2 buffer, so the
   whole frame is served from one consistent buffer. */
/* Set to 1 when the packet just handed out is the LAST of the current frame,
   so the class can set the UVC payload-header EOF bit on it. Windows needs EOF
   to present uncompressed (YUY2) frames. Read by USBD_VIDEO_DataIn(). */
volatile uint8_t UVC_LastPacket = 0U;

static int8_t VIDEO_Itf_Data(uint8_t **pbuf, uint16_t *psize, uint16_t *pcktidx)
{
  static const uint8_t *frame      = 0;
  static uint32_t       frame_size = 0U;
  static uint16_t       packet_index = 0U;   /* MUST be >8-bit: a 320x240 YUY2 frame
                                                is 302 packets; a uint8_t wraps at 256,
                                                so EOF was never reached -> black screen. */

  const uint32_t payload = (uint32_t)(UVC_PACKET_SIZE - (UVC_HEADER_PACKET_CNT * 2U));

  if (packet_index == 0U)
  {
    frame      = UVC_Capture_GetFrame();
    frame_size = UVC_Capture_FrameSize();
  }

  uint32_t packet_count = frame_size / payload;                 /* full 510-byte packets */
  uint32_t remainder    = frame_size % payload;
  uint32_t total        = (remainder != 0U) ? (packet_count + 1U) : packet_count;

  if (packet_index < packet_count)
  {
    *psize = (uint16_t)UVC_PACKET_SIZE;                         /* 2 hdr + 510 data */
    *pbuf  = (uint8_t *)(frame + (packet_index * payload));
  }
  else
  {
    *psize = (uint16_t)(remainder + (UVC_HEADER_PACKET_CNT * 2U)); /* last partial packet */
    *pbuf  = (uint8_t *)(frame + (packet_index * payload));
  }

  *pcktidx = packet_index;

  /* Mark the final packet of the frame -> class sets EOF on it. */
  UVC_LastPacket = (packet_index == (total - 1U)) ? 1U : 0U;

  packet_index++;
  if (packet_index >= total)
  {
    packet_index = 0U;   /* next call re-latches the next frame */
  }

  return 0;
}
