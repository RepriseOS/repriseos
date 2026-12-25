/* SPDX-License-Identifier: GPL-3.0-only */
/* Ids of the sites only the core binds (site_table_core.inc): the FNV-1a
 * hash of each name, as for the named sites of rv_sites.h. */
#pragma once

#define RV_CORE_SITE_USBHID_Activate_slot 0x9c3d57e7u
#define RV_CORE_SITE_USBHID_Deactivate_slot 0x435bebe6u
#define RV_CORE_SITE_USBHID_HandleControlWrite_slot 0x86434daeu
#define RV_CORE_SITE_USBHID_SendFramedBytes_slot 0x28f03adau
#define RV_CORE_SITE_USBHIDTransport_SendFramedBytes_slot 0x3f0881cdu
#define RV_CORE_SITE_USB_HandleStandardDeviceRead_call 0xd1d3039cu
#define RV_CORE_SITE_USB_SelectConfigurationOrder_call 0x99c4cde9u
#define RV_CORE_SITE_SerialAccessory_ParseRing_call 0x7690c648u
#define RV_CORE_SITE_Serial_WritePort1_call 0xd05b60dau
#define RV_CORE_SITE_ResistorAccessoryTask_Run_Rearm_call 0x19f2f08au
#define RV_CORE_SITE_ResistorAccessoryTask_Run_Init_call 0x690a18c3u
#define RV_CORE_SITE_ResistorAccessoryTask_Run_StartAutobaud_call 0x187e184cu
#define RV_CORE_SITE_SCSI_RequestMedium_call 0x5ef361fbu
#define RV_CORE_SITE_USBMSC_ProcessCommandBlockWrapper_call 0x72be594au
