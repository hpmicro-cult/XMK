/*
 * Copyright (c) 2022 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#define DBG_TAG "interface usb"

#include "main.h"
#include "log.h"
#include "interface.h"
#include "lamp_array.h"
#include "usbd_core.h"
#include "usbd_hid.h"
#include "usb_descriptor.c"
#include "hpm_gpio_drv.h"
#include <string.h>

extern void interface_usbd_evt_cb(uint8_t busid, uint8_t event);
extern void intf0_ep0_in_cb(uint8_t busid, uint8_t ep, uint32_t size);
extern void intf0_ep1_out_cb(uint8_t busid, uint8_t ep, uint32_t size);
extern void intf1_ep0_in_cb(uint8_t busid, uint8_t ep, uint32_t size);
extern void intf1_ep1_out_cb(uint8_t busid, uint8_t ep, uint32_t size);

static struct usbd_interface intf0;
static struct usbd_interface intf1;

#if defined(JOYSTICK_ENABLE) || defined(XINPUT_ENABLE)
extern void intf2_ep0_in_cb(uint8_t busid, uint8_t ep, uint32_t size);
extern void intf2_ep1_out_cb(uint8_t busid, uint8_t ep, uint32_t size);
static struct usbd_interface intf2;
static bool intf2_active;

// IN endpoint for USB interface 2.
struct usbd_endpoint intf2_ep0_in = {
    .ep_cb = intf2_ep0_in_cb,
    .ep_addr = USBD_IF2_AL0_EP0_ADDR,
};

// OUT endpoint for USB interface 2.
struct usbd_endpoint intf2_ep1_out = {
    .ep_cb = intf2_ep1_out_cb,
    .ep_addr = USBD_IF2_AL0_EP1_ADDR,
};
#endif

#ifdef LAMPARRAY_ENABLE
static struct usbd_interface lamp_intf;
static struct usbd_endpoint lamp_ep_in = {
    .ep_cb = NULL,
    .ep_addr = USBD_LAMPARRAY_AL0_EP_IN_ADDR,
};
#endif

struct usbd_endpoint intf0_ep0_in = {
    .ep_cb = intf0_ep0_in_cb,
    .ep_addr = USBD_IF0_AL0_EP0_ADDR,
};

struct usbd_endpoint intf0_ep1_out = {
    .ep_cb = intf0_ep1_out_cb,
    .ep_addr = USBD_IF0_AL0_EP1_ADDR,
};

struct usbd_endpoint intf1_ep0_in = {
    .ep_cb = intf1_ep0_in_cb,
    .ep_addr = USBD_IF1_AL0_EP0_ADDR,
};

struct usbd_endpoint intf1_ep1_out = {
    .ep_cb = intf1_ep1_out_cb,
    .ep_addr = USBD_IF1_AL0_EP1_ADDR,
};

#include "game_controller_common.h"
#include "eeprom.h"
#include "eemap.h"

bool interface_usb_intf2_active(void)
{
#if defined(JOYSTICK_ENABLE) || defined(XINPUT_ENABLE)
    return intf2_active;
#else
    return false;
#endif
}

extern struct usb_msosv1_descriptor msosv1_desc;
extern const uint8_t compatIdDescriptor[];

enum {
    COMPAT_ID_DESCRIPTOR_LENGTH = 0x28,
    COMPAT_ID_DESCRIPTOR_COMPATIBLE_ID_INDEX = 18,
    COMPAT_ID_DESCRIPTOR_COMPATIBLE_ID_LENGTH = 8,
    COMPAT_ID_DESCRIPTOR_SUBCOMPAT_ID_INDEX = 26,
    COMPAT_ID_DESCRIPTOR_SUBCOMPAT_ID_LENGTH = 8,
};

static uint8_t compat_id_descriptor_without_xinput[COMPAT_ID_DESCRIPTOR_LENGTH];

/* Select the MS OS compatible ID for the active USB mode. */
static void interface_usb_set_xinput_msos_desc(bool xinput_enabled)
{
    if (xinput_enabled) {
        msosv1_desc.compat_id = compatIdDescriptor;
    } else {
        memcpy(compat_id_descriptor_without_xinput, compatIdDescriptor, COMPAT_ID_DESCRIPTOR_LENGTH);
        memset(compat_id_descriptor_without_xinput + COMPAT_ID_DESCRIPTOR_COMPATIBLE_ID_INDEX, 0,
               COMPAT_ID_DESCRIPTOR_COMPATIBLE_ID_LENGTH);
        memset(compat_id_descriptor_without_xinput + COMPAT_ID_DESCRIPTOR_SUBCOMPAT_ID_INDEX, 0,
               COMPAT_ID_DESCRIPTOR_SUBCOMPAT_ID_LENGTH);

        msosv1_desc.compat_id = compat_id_descriptor_without_xinput;
    }

    /* No extended properties are advertised. EP0 stalls requests for them. */
    msosv1_desc.comp_id_property = NULL;
}

int interface_usb_init(void)
{
    bool xinput_active = false;
#ifdef XINPUT_ENABLE
    uint8_t xinput_flg = eeprom_read_byte((uint8_t *)OFFSET_GAME_CONTROLLER_MODE_START + EECONFIG_BASE_SIZE);
    xinput_active = ((xinput_flg & GC_MASK_XINPUT) == GC_MASK_XINPUT);
#endif

    board_init_usb_pins();
    intc_set_irq_priority(CONFIG_HPM_USBD_IRQn, 2);
#ifdef SERIAL_NUMBER_USE_HARDWARE_ID
    usb_serial_number_init();
#endif
#ifdef LAMPARRAY_ENABLE
    lamp_array_reset();
#endif
    if (xinput_active) {
        interface_usb_set_xinput_msos_desc(true);
        usbd_desc_register(USB_BUSID, usbd_descriptor_xinput);
        usbd_add_interface(USB_BUSID, usbd_hid_init_intf(USB_BUSID, &intf0, usbd_hid_0_report_descriptor_xinput,
                                                         USBD_IF0_AL0_HID_AND_XINPUT_REPORT_DESC_SIZE));
    } else {
        interface_usb_set_xinput_msos_desc(false);
        usbd_desc_register(USB_BUSID, usbd_descriptor);
        usbd_add_interface(USB_BUSID, usbd_hid_init_intf(USB_BUSID, &intf0, usbd_hid_0_report_descriptor,
                                                         USBD_IF0_AL0_HID_REPORT_DESC_SIZE));
    }
    /* Windows can reuse its cached OS vendor code without reading string 0xEE. */
    usbd_msosv1_desc_register(USB_BUSID, &msosv1_desc);
    usbd_add_interface(USB_BUSID, usbd_hid_init_intf(USB_BUSID, &intf1, usbd_hid_1_report_descriptor,
                                                     USBD_IF1_AL0_HID_REPORT_DESC_SIZE));
#if defined(JOYSTICK_ENABLE) || defined(XINPUT_ENABLE)
    intf2_active = false;
#ifdef JOYSTICK_ENABLE
    if (xinput_active) {
        usbd_add_interface(USB_BUSID, &intf2);
        intf2_active = true;
    } else {
        usbd_add_interface(USB_BUSID, usbd_hid_init_intf(USB_BUSID, &intf2, usbd_hid_2_report_descriptor,
                                                         USBD_IF2_AL0_HID_JOYSTICK_REPORT_DESC_SIZE));
        intf2_active = true;
    }
#else
    if (xinput_active) {
        usbd_add_interface(USB_BUSID, &intf2);
        intf2_active = true;
    }
#endif
#endif
#ifdef LAMPARRAY_ENABLE
    usbd_add_interface(USB_BUSID, usbd_hid_init_intf(USB_BUSID, &lamp_intf, usbd_hid_lamp_array_report_descriptor,
                                                     USBD_LAMPARRAY_HID_REPORT_DESC_SIZE));
#endif
    usbd_add_endpoint(USB_BUSID, &intf0_ep0_in);
    usbd_add_endpoint(USB_BUSID, &intf0_ep1_out);
    usbd_add_endpoint(USB_BUSID, &intf1_ep0_in);
    usbd_add_endpoint(USB_BUSID, &intf1_ep1_out);
#if defined(JOYSTICK_ENABLE) || defined(XINPUT_ENABLE)
    if (intf2_active) {
        usbd_add_endpoint(USB_BUSID, &intf2_ep0_in);
        usbd_add_endpoint(USB_BUSID, &intf2_ep1_out);
    }
#endif
#ifdef LAMPARRAY_ENABLE
    usbd_add_endpoint(USB_BUSID, &lamp_ep_in);
#endif
    usbd_initialize(USB_BUSID, CONFIG_HPM_USBD_BASE, interface_usbd_evt_cb);

    return 0;
}

/*
 * Appendix G: HID Request Support Requirements
 *
 * The following table enumerates the requests that need to be supported by various types of HID class devices.
 * Device type     GetReport   SetReport   GetIdle     SetIdle     GetProtocol SetProtocol
 * ------------------------------------------------------------------------------------------
 * Boot Mouse      Required    Optional    Optional    Optional    Required    Required
 * Non-Boot Mouse  Required    Optional    Optional    Optional    Optional    Optional
 * Boot Keyboard   Required    Optional    Required    Required    Required    Required
 * Non-Boot Keybrd Required    Optional    Required    Required    Optional    Optional
 * Other Device    Required    Optional    Optional    Optional    Optional    Optional
 */
extern volatile uint8_t interface_usb_idle;
extern volatile uint8_t interface_usb_protocol;
void usbd_hid_get_report(uint8_t busid, uint8_t intf, uint8_t report_id, uint8_t report_type, uint8_t **data,
                         uint32_t *len)
{
    (void)busid;
#ifdef LAMPARRAY_ENABLE
    if (intf == lamp_intf.intf_num) {
        lamp_array_get_report(report_id, report_type, data, len);
        return;
    }
#endif
    LOG_I("HID Class request, get report, intf %d, id %d, type %d\r\n", intf, report_id, report_type);
    (void)intf;
    (void)report_id;
    (void)report_type;
    if (data && *data && len && *len > 0) {
        (*data)[0] = 0;
        *len = 1;
    } else if (len) {
        *len = 0;
    }
}

uint8_t usbd_hid_get_idle(uint8_t busid, uint8_t intf, uint8_t report_id)
{
    LOG_I("HID Class request, get idle, intf %d, id %d, idle %d\r\n", intf, report_id, interface_usb_idle);
    (void)busid;
    (void)intf;
    (void)report_id;
    return interface_usb_idle;
}

uint8_t usbd_hid_get_protocol(uint8_t busid, uint8_t intf)
{
    LOG_I("HID Class request, get protocol, intf %d, protocol %d\r\n", intf, interface_usb_protocol);
    (void)busid;
    (void)intf;
    return interface_usb_protocol;
}

void usbd_hid_set_report(uint8_t busid, uint8_t intf, uint8_t report_id, uint8_t report_type, uint8_t *report,
                         uint32_t report_len)
{
    (void)busid;
#ifdef LAMPARRAY_ENABLE
    if (intf == lamp_intf.intf_num) {
        lamp_array_set_report(report_id, report_type, report, report_len);
        return;
    }
#endif
    LOG_I("HID Class request, set report, intf %d, id %d, type %d, len %d\r\n", intf, report_id, report_type,
          report_len);
    (void)intf;
    (void)report_id;
    (void)report_type;
    (void)report;
    (void)report_len;
}

void usbd_hid_set_idle(uint8_t busid, uint8_t intf, uint8_t report_id, uint8_t duration)
{
    LOG_I("HID Class request, set idle, intf %d, id %d, idle %d\r\n", intf, report_id, interface_usb_idle);
    (void)busid;
    (void)intf;
    (void)report_id;
    (void)duration;
    interface_usb_idle = duration;
}

void usbd_hid_set_protocol(uint8_t busid, uint8_t intf, uint8_t protocol)
{
    LOG_I("HID Class request, set protocol, intf %d, protocol %d\r\n", intf, protocol);
    (void)busid;
    (void)intf;
    (void)protocol;
    interface_usb_protocol = protocol;
}

bool usb_report_get_protocol(void)
{
    return interface_usb_protocol;
}
