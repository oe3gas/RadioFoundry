# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
## title: Packet radio
## summary: For 1200 baud packet radio: TinyBox mail and chat, a terminal on the radio, and a TNC for a computer. FM voice stays.
## Works in the VFO. Leaves out channels, contacts and digital voice modes other than DMR.
##
## A release variant (make VARIANT=packet). FM voice, scanning, APRS, the KISS TNC and the network link to a computer
## (PPP or USB: KISS over TCP, rig control, the web page) stay. DMR's core stays too: on some radios the received FM
## audio reaches the packet decoder through the DMR chip's driver, and the network link is built on its IP gateway.
## The switches it turns on follow their hardware: a radio that can't decode packets gets none of them.

# The packet TNC and the terminal (docs/spec/aprs.md 9.2, 9.3)
CONFIG_PACKET_TNC ?= $(CONFIG_APRS_RX)
CONFIG_PACKET_TERM ?= $(CONFIG_PACKET_TNC)
# Mail, bulletins and chat of a TinyBox mailbox as pages (9.5)
CONFIG_PACKET_TBC ?= $(CONFIG_PACKET_TERM)
# Packet radio and APRS in the main menu, the VFO only, the packet TNC always on (9.4)
CONFIG_PACKET_FIRST ?= $(CONFIG_PACKET_TERM)
# Received FM audio on a computer over the same network link
CONFIG_NET_USRP ?= $(CONFIG_DMR_IP_GATEWAY)
# Other digital voice modes: not used for packet radio, and the room goes to the terminal
CONFIG_P25 ?= n
CONFIG_NXDN ?= n
CONFIG_YSF ?= n
# DMR hotspot for a computer
CONFIG_HOTSPOT ?= n
# DMR text, locations and registration
CONFIG_DMR_SMS ?= n
CONFIG_DMR_GPS ?= n
CONFIG_DMR_ARS ?= n
CONFIG_DMR_LRRP ?= n
# DMR networks: trunking, roaming and the emergency alarm
CONFIG_DMR_TRUNK ?= n
CONFIG_DMR_ROAMING ?= n
CONFIG_DMR_EMERGENCY ?= n
# Encryption that hides the meaning of a message isn't allowed on the amateur bands in most countries
CONFIG_DMR_PRIVACY ?= n
# The repeater on one frequency (SFR) is for DMR only
CONFIG_SFR ?= n
# Zones sent to other radios by DMR
CONFIG_ZONE_SHARE ?= n
# The DMR ID database's compact form
CONFIG_IDDB_COMPACT ?= n
# Network management for fleets of radios
CONFIG_SNMP ?= n
# Broadcast FM and AM receive
CONFIG_BCAST_FM ?= n
CONFIG_AM_RX ?= n
# Channels, zones and contacts aren't in this build's menu: it works in the VFO
CONFIG_CHANNEL_LIST ?= n
CONFIG_CHANNEL_EDIT ?= n
CONFIG_ZONE_EDIT ?= n
CONFIG_CONTACT_EDIT ?= n
