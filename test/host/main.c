/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <unity.h>

#include <stdio.h>

#include "fakes.h"

// Every test starts from a freshly booted kernel on a fresh fake machine.
void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_alarm_tests(void);
void run_ptimer_tests(void);
void run_cyclic_tests(void);
void run_errno_tests(void);
void run_event_flag_tests(void);
void run_fixed_memory_pool_tests(void);
void run_fixture_tests(void);
void run_intctl_tests(void);
void run_asm_interrupt_tests(void);
void run_pending_int_tests(void);
void run_interrupt_state_tests(void);
void run_isr_context_tests(void);
void run_list_tests(void);
void run_mailbox_tests(void);
void run_message_buffer_tests(void);
void run_micro_wait_tests(void);
void run_clock_frequency_tests(void);
void run_cache_tests(void);
void run_power_tests(void);
void run_sysconf_tests(void);
void run_fastlock_tests(void);
void run_kmalloc_tests(void);
void run_objname_tests(void);
void run_regops_tests(void);
void run_dbgspt_list_tests(void);
void run_dbgspt_ref_tests(void);
void run_dbgspt_que_tests(void);
void run_dbgspt_time_tests(void);
void run_dbgspt_name_tests(void);
void run_dbgspt_hook_tests(void);
void run_device_tests(void);
void run_deviceinfo_tests(void);
void run_devicelarge_tests(void);
void run_deviceio_tests(void);
void run_mutex_tests(void);
void run_memset_tests(void);
void run_object_id_tests(void);
void run_ready_queue_tests(void);
void run_semaphore_tests(void);
void run_subsystem_tests(void);
void run_system_state_tests(void);
void run_system_time_tests(void);
void run_task_event_tests(void);
void run_task_exception_tests(void);
void run_task_priority_tests(void);
void run_task_ref_tests(void);
void run_task_suspend_tests(void);
void run_task_terminate_tests(void);
void run_task_tests(void);
void run_timeout_ticks_tests(void);
void run_timer_tests(void);
void run_usec_clock_tests(void);
void run_usec_timers_tests(void);
void run_usec_wait_tests(void);
void run_variable_memory_pool_tests(void);
void run_wait_tests(void);
void run_wait_context_tests(void);
void run_wait_disable_tests(void);

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  run_alarm_tests();
  run_ptimer_tests();
  run_cyclic_tests();
  run_errno_tests();
  run_event_flag_tests();
  run_fixed_memory_pool_tests();
  run_fixture_tests();
  run_intctl_tests();
  run_asm_interrupt_tests();
  run_pending_int_tests();
  run_interrupt_state_tests();
  run_isr_context_tests();
  run_list_tests();
  run_mailbox_tests();
  run_message_buffer_tests();
  run_micro_wait_tests();
  run_clock_frequency_tests();
  run_cache_tests();
  run_power_tests();
  run_sysconf_tests();
  run_fastlock_tests();
  run_kmalloc_tests();
  run_objname_tests();
  run_regops_tests();
  run_dbgspt_list_tests();
  run_dbgspt_ref_tests();
  run_dbgspt_que_tests();
  run_dbgspt_time_tests();
  run_dbgspt_name_tests();
  run_dbgspt_hook_tests();
  run_device_tests();
  run_deviceinfo_tests();
  run_devicelarge_tests();
  run_deviceio_tests();
  run_mutex_tests();
  run_memset_tests();
  run_object_id_tests();
  run_ready_queue_tests();
  run_semaphore_tests();
  run_subsystem_tests();
  run_system_state_tests();
  run_system_time_tests();
  run_task_event_tests();
  run_task_exception_tests();
  run_task_priority_tests();
  run_task_ref_tests();
  run_task_suspend_tests();
  run_task_terminate_tests();
  run_task_tests();
  run_timeout_ticks_tests();
  run_timer_tests();
  run_usec_clock_tests();
  run_usec_timers_tests();
  run_usec_wait_tests();
  run_variable_memory_pool_tests();
  run_wait_tests();
  run_wait_context_tests();
  run_wait_disable_tests();
  return UNITY_END();
}
