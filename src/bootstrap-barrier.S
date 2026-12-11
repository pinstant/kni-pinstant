/* SPDX-License-Identifier: MIT
 * ZeroLib-only reference store: x14 destination, x15 reference.
 * NOT a GC write barrier. This file must not be used with a collector.
 */
.text
.global RhpCheckedAssignRefArm64
.type RhpCheckedAssignRefArm64, %function
RhpCheckedAssignRefArm64:
    str x15, [x14]
    ret
.size RhpCheckedAssignRefArm64, .-RhpCheckedAssignRefArm64
