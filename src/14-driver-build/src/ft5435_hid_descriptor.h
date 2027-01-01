/*++
 * ft5435_hid_descriptor.h
 * HID Multitouch Report Descriptor (5-point touch, 1080x1920) untuk
 * FocalTech FT5435 di Xiaomi Mi A1 (tissot / MSM8953) via Windows Virtual HID Framework (VHF).
 *
 * Layout data FT5435 dari register 0x02 (2 + 6*5 = 32 byte, bit-bang I2C addr 0x38):
 *   reg 0x02        : TD_STATUS (jumlah titik sentuh = buf[0] & 0x0F)
 *   reg 0x03..0x06  : P1 (event=b0>>6, x=((b0&0x0F)<<8)|b1, id=b2>>4, y=((b2&0x0F)<<8)|b3)
 *   stride = 6 byte per titik (max 5 titik)
 --*/

#pragma once

#include <ntddk.h>

#define FT5435_MAX_CONTACTS     5
#define FT5435_LOGICAL_MAX_X    1079
#define FT5435_LOGICAL_MAX_Y    1919
#define REPORT_ID_MULTITOUCH    0x01

#pragma pack(push, 1)
typedef struct _FT5435_HID_CONTACT {
    UCHAR  TipSwitch : 1;
    UCHAR  Padding   : 7;
    UCHAR  ContactId;
    USHORT X;
    USHORT Y;
} FT5435_HID_CONTACT;

typedef struct _FT5435_HID_REPORT {
    UCHAR              ReportId;
    FT5435_HID_CONTACT Contacts[FT5435_MAX_CONTACTS];
    UCHAR              ContactCount;
} FT5435_HID_REPORT;
#pragma pack(pop)

/* Descriptor ringkas: 1 kontak berulang x5 + Contact Count (Usage Page 0x0D Digitizers) */
static const UCHAR g_Ft5435HidReportDescriptor[] = {
    0x05, 0x0D,        /* Usage Page (Digitizer) */
    0x09, 0x04,        /* Usage (Touch Screen) */
    0xA1, 0x01,        /* Collection (Application) */
    0x85, REPORT_ID_MULTITOUCH,

    /* --- 5 Finger Collections (masing-masing Tip + ContactId + X + Y) --- */
#define FINGER_DESC \
    0x09, 0x22,        /* Usage (Finger) */ \
    0xA1, 0x02,        /* Collection (Logical) */ \
      0x09, 0x42,      /*   Usage (Tip Switch) */ \
      0x15, 0x00,      /*   Logical Minimum (0) */ \
      0x25, 0x01,      /*   Logical Maximum (1) */ \
      0x75, 0x01,      /*   Report Size (1) */ \
      0x95, 0x01,      /*   Report Count (1) */ \
      0x81, 0x02,      /*   Input (Data,Var,Abs) */ \
      0x75, 0x07,      /*   Report Size (7) padding */ \
      0x95, 0x01,      /*   Report Count (1) */ \
      0x81, 0x03,      /*   Input (Const,Var,Abs) */ \
      0x09, 0x51,      /*   Usage (Contact Identifier) */ \
      0x75, 0x08,      /*   Report Size (8) */ \
      0x95, 0x01,      /*   Report Count (1) */ \
      0x25, 0x0F,      /*   Logical Maximum (15) */ \
      0x81, 0x02,      /*   Input (Data,Var,Abs) */ \
      0x05, 0x01,      /*   Usage Page (Generic Desktop) */ \
      0x09, 0x30,      /*   Usage (X) */ \
      0x15, 0x00,      /*   Logical Minimum (0) */ \
      0x26, 0x37, 0x04,/*   Logical Maximum (1079) */ \
      0x75, 0x10,      /*   Report Size (16) */ \
      0x95, 0x01,      /*   Report Count (1) */ \
      0x81, 0x02,      /*   Input (Data,Var,Abs) */ \
      0x09, 0x31,      /*   Usage (Y) */ \
      0x15, 0x00,      /*   Logical Minimum (0) */ \
      0x26, 0x7F, 0x07,/*   Logical Maximum (1919) */ \
      0x81, 0x02,      /*   Input (Data,Var,Abs) */ \
      0x05, 0x0D,      /*   Usage Page (Digitizer) */ \
    0xC0               /* End Collection */

    FINGER_DESC,
    FINGER_DESC,
    FINGER_DESC,
    FINGER_DESC,
    FINGER_DESC,
#undef FINGER_DESC

    0x09, 0x54,        /* Usage (Contact Count) */
    0x15, 0x00,
    0x25, FT5435_MAX_CONTACTS,
    0x75, 0x08,
    0x95, 0x01,
    0x81, 0x02,        /* Input (Data,Var,Abs) */

    0xC0               /* End Collection */
};
