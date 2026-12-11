/* SPDX-License-Identifier: MIT
 * Tail branches preserve the original caller's stack/varargs ABI.
 */
.text
.balign 4
.global _setjmp
.type _setjmp,%function
_setjmp: b setjmp
.global __longjmp_chk
.type __longjmp_chk,%function
__longjmp_chk: b longjmp
.global __isoc99_sscanf
.type __isoc99_sscanf,%function
__isoc99_sscanf: b sscanf
