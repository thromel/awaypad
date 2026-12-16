// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_PSNDEVICES_H
#define CHIAKI_PSNDEVICES_H

#include <chiaki/common.h>

// Both CURLOPT_FAILONERROR and the explicit response check use this mapping.
static inline ChiakiErrorCode chiaki_psn_device_list_http_error(long status)
{
    return status == 401 ? CHIAKI_ERR_HTTP_UNAUTHORIZED : CHIAKI_ERR_HTTP_NONOK;
}

#endif
