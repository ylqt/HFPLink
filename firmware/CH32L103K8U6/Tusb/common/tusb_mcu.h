/*
 * SPDX-FileCopyrightText: Copyright (c) 2021, Ha Thach (tinyusb.org)
 * SPDX-License-Identifier: MIT
 *
 * This file is part of the TinyUSB stack.
 */

#pragma once

// HFPLink: CH32L103K8U6, full-speed USB device with independent IN/OUT buffers.
#if CFG_TUSB_MCU != OPT_MCU_CH32L103K8U6 || !CFG_TUD_WCH_USBIP_USBFS
  #error HFPLink requires CH32L103K8U6 USBFS
#endif

#define TUP_ARCH_STRICT_ALIGN 1
#define TUP_MCU_MULTIPLE_CORE 0
#define TUP_USBIP_WCH_USBFS
#define TUP_DCD_ENDPOINT_MAX 8
#define TUP_RHPORT_HIGHSPEED 0
#define TUP_DCD_EDPT_ISO_ALLOC
#define CFG_TUD_ENDPOINT_ONE_DIRECTION_ONLY 0

#ifndef TU_ATTR_FAST_FUNC
  #define TU_ATTR_FAST_FUNC
#endif
