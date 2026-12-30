/* SPDX-License-Identifier: GPL-3.0-only
 * From MATRIX's preview_chip_gate: use pinned loader's geometry policy.
 * No actual chip access here; physical writes are NOT validated by this test.
 */
#include <assert.h>
#include "device_read.h"
int main(void)
{
    assert(ml_device_supported_write(0x856014u, 1048576u));
    assert(ml_device_supported_write(0xb36014u, 1048576u));
    assert(!ml_device_supported_write(0x856014u, 524288u));
    assert(!ml_device_supported_write(0xb36014u, 2097152u));
    assert(!ml_device_supported_write(0xabcdefu, 1048576u));
    return 0;
}
