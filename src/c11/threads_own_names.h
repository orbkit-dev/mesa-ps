/*
 * Copyright © 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Link names of Mesa's C11 thread functions when the drivers are archives inside a program. The program's C
 * library has functions with the standard names and other values of thrd_success, so each side needs its own.
 */
#ifndef C11_THREADS_OWN_NAMES_H_INCLUDED_
#define C11_THREADS_OWN_NAMES_H_INCLUDED_

#pragma redefine_extname call_once mesa_call_once
#pragma redefine_extname cnd_broadcast mesa_cnd_broadcast
#pragma redefine_extname cnd_destroy mesa_cnd_destroy
#pragma redefine_extname cnd_init mesa_cnd_init
#pragma redefine_extname cnd_signal mesa_cnd_signal
#pragma redefine_extname cnd_timedwait mesa_cnd_timedwait
#pragma redefine_extname cnd_wait mesa_cnd_wait
#pragma redefine_extname mtx_destroy mesa_mtx_destroy
#pragma redefine_extname mtx_init mesa_mtx_init
#pragma redefine_extname mtx_lock mesa_mtx_lock
#pragma redefine_extname mtx_timedlock mesa_mtx_timedlock
#pragma redefine_extname mtx_trylock mesa_mtx_trylock
#pragma redefine_extname mtx_unlock mesa_mtx_unlock
#pragma redefine_extname thrd_create mesa_thrd_create
#pragma redefine_extname thrd_current mesa_thrd_current
#pragma redefine_extname thrd_detach mesa_thrd_detach
#pragma redefine_extname thrd_equal mesa_thrd_equal
#pragma redefine_extname thrd_exit mesa_thrd_exit
#pragma redefine_extname thrd_join mesa_thrd_join
#pragma redefine_extname thrd_sleep mesa_thrd_sleep
#pragma redefine_extname thrd_yield mesa_thrd_yield
#pragma redefine_extname tss_create mesa_tss_create
#pragma redefine_extname tss_delete mesa_tss_delete
#pragma redefine_extname tss_get mesa_tss_get
#pragma redefine_extname tss_set mesa_tss_set

#endif
