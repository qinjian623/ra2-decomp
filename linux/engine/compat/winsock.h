// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The Win32 stdcall ABI and glibc's cdecl socket ABI must not share symbols.
#define socket ra2_socket
#define bind ra2_bind
#define getsockname ra2_getsockname
#define getsockopt ra2_getsockopt
#define setsockopt ra2_setsockopt
#define recvfrom ra2_recvfrom
#define sendto ra2_sendto
#define inet_ntoa ra2_inet_ntoa
#define gethostbyname ra2_gethostbyname
#define htonl ra2_htonl
#define htons ra2_htons
#define ntohl ra2_ntohl
#define ntohs ra2_ntohs
#include_next <winsock.h>
