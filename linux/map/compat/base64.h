// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
int Base64_Encode(const void *source, int length, void *dest, int capacity);
int Base64_Decode(const void *source, int length, void *dest, int capacity);
