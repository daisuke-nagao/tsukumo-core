# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Run an interrupt suite and check the PLIC completion MMIO trace."""

import re
import subprocess
import sys
import tempfile
from pathlib import Path


EXPECTED = {
    "handler_runs_with_its_interrupt_number": [10, 10],
    "hook_runs_around_hlng_handler_and_stops_when_cleared": [10, 10],
    "hook_does_not_touch_ta_asm_handlers": [10] * 6,
    "end_of_int_is_idempotent_for_hlng_with_disabled_source": [10],
    "end_of_int_lets_still_asserted_source_be_raised_again": [10, 10],
    "handler_runs_as_isr_and_its_wakeup_switches_at_trap_exit": [10],
    "enable_int_delivers_request_that_waited_while_disabled": [10],
    "check_int_observes_disabled_pending_source_without_consuming_it": [10],
    "clear_int_discards_disabled_pending_uart": [10],
    "clear_int_discards_enabled_pending_uart": [10],
    "clear_int_claims_pending_source_below_threshold": [10],
    "clear_int_discards_pending_uart_with_zero_priority": [10],
    "clear_int_preserves_simultaneous_non_target_request": [10, 11],
    "clear_int_with_no_pending_source_has_no_completion": [],
    "clear_int_does_not_complete_active_uncompleted_claim": [10],
    "clear_int_handles_new_pending_request_after_end_of_int": [10, 10],
    "tk_def_int_replaces_old_definition": [10],
    "tk_def_int_serves_source_that_waited_without_handler": [10, 10],
    "tk_def_int_refuses_bad_definitions_and_keeps_old_one": [10],
    "tk_def_int_refuses_calls_from_isr_or_with_interrupts_off": [10],
    "enable_int_serves_again_source_that_handler_switched_off": [10, 10],
    "enable_int_with_bad_number_or_level_changes_nothing": [],
    "interrupt_stack_runs_schedule_in_every_trap": [10],
    "interrupt_stack_runs_timer_handler": [],
    "interrupt_keeps_task_registers": [10],
    "trap_exit_switch_keeps_task_registers": [10],
    "isr_depth_rises_by_one_per_trap_and_drops_back": [10],
    "interrupt_stack_has_room_for_deepest_paths": [10],
    "timer_waits_for_handler_that_has_interrupts_on": [11, 10],
    "nested_interrupt_higher_priority_source_interrupts_handler": [11, 10],
    "clear_int_from_inner_handler_preserves_active_outer_claim": [11, 10],
    "nested_interrupt_same_or_lower_priority_source_waits_for_handler": [10, 11, 10, 11],
    "nested_interrupt_woken_task_runs_after_outermost_handler": [11, 10],
    "nested_interrupt_keeps_task_registers": [11, 10],
    "interrupt_stack_holds_nested_handlers": [11, 10],
    "tk_ret_int_restores_frame_and_dispatches_in_external_trap": [10, 10, 10],
    "asm_handler_direct_return_restores_frame_and_leaves_dispatch_pending": [10, 10, 10],
    "nested_interrupt_asm_outer_hlng_inner_dispatches_at_outer_exit": [11, 10],
    "nested_interrupt_hlng_outer_asm_inner_direct_return_defers_dispatch": [11, 10],
    "nested_interrupt_hlng_outer_asm_inner_tk_ret_int_defers_dispatch": [11, 10],
    "nested_interrupt_asm_outer_hlng_inner_end_outer_before_inner_exit": [10, 11],
    "nested_interrupt_hlng_outer_asm_inner_end_outer_before_inner_exit": [10, 11],
    "nested_interrupt_hlng_outer_asm_inner_tk_ret_int_end_outer_before_inner_exit": [10, 11],
    "end_of_int_from_tk_ret_int_is_idempotent": [10, 10, 10],
    "end_of_int_from_direct_return_is_idempotent": [10, 10, 10],
    "end_of_int_from_tk_ret_int_completes_with_single_call": [10, 10, 10],
    "end_of_int_from_direct_return_completes_with_single_call": [10, 10, 10],
    "hlng_handler_returning_with_interrupts_on_completes_with_them_off": [10],
    "nested_hlng_handler_returning_with_interrupts_on_completes_with_them_off": [11, 11, 10],
    "hlng_handler_returning_with_interrupts_on_lets_timer_and_dispatch_run_after_exit": [10],
    "tk_sta_tsk_by_isr_right_after_tk_ext_tsk_starts_task_anew": [10],
    "tk_cre_tsk_by_isr_in_tcb_freed_by_tk_exd_tsk_starts_task_anew": [10],
}


def _source(level):
    """The source of a level of the nested chain of interrupt_depth.c."""
    return 10 if level % 2 else 11


def _depth_expected(depth):
    """The EOI writes of each case of interrupt_depth.c built for depth levels.

    Level k (2 to depth-1) completes the claim of level k-1 before it raises
    level k+1, so the outer claims are complete before the chain unwinds; the
    deepest level's exit then completes its own claim and level depth-1's exit
    its own. In the late-request cases the deepest level completes level
    depth-1's claim itself, and the late request adds one more completion.
    """
    outer = [_source(level) for level in range(1, depth - 1)]
    chain = outer + [_source(depth), _source(depth - 1)]
    late = outer + [_source(depth - 1), _source(depth), _source(depth - 1)]
    cases = dict.fromkeys(DEPTH_CHAIN_CASES, chain)
    cases.update(dict.fromkeys(DEPTH_LATE_CASES, late))
    # A chain of two levels, whatever the depth the suite is built for.
    cases.update(dict.fromkeys(DEPTH_TWO_LEVEL_CASES, [_source(2), _source(1)]))
    return cases


DEPTH_CHAIN_CASES = (
    "nested_interrupt_c_handlers_nest_to_full_depth",
    "nested_interrupt_asm_handlers_with_tk_ret_int_outside",
    "nested_interrupt_asm_handlers_with_direct_return_outside",
    "nested_interrupt_c_odd_asm_even_levels_with_tk_ret_int",
    "nested_interrupt_c_odd_asm_even_levels_with_direct_return",
    "nested_interrupt_asm_odd_c_even_levels_with_tk_ret_int",
    "nested_interrupt_asm_odd_c_even_levels_with_direct_return",
)
DEPTH_TWO_LEVEL_CASES = (
    "nested_interrupt_c_handler_calls_match_single_level_and_defer_dispatch",
)
DEPTH_LATE_CASES = (
    "nested_interrupt_same_priority_request_waits_for_deepest_level",
    "nested_interrupt_lower_priority_request_waits_for_whole_chain",
)

# The expected sets by suite; --expect=<name> picks one.
EXPECTED_SETS = {
    "interrupt": EXPECTED,
    # TA_ASM tasks: no interrupt completes while they run.
    "asm-task": {
        "asm_task_runs_entry_and_ends_by_every_termination_path": [],
        "asm_task_restart_rebuilds_entry_and_arguments": [],
        "asm_task_tcb_reuse_starts_with_fresh_arguments": [],
    },
    # One completion for each case that serves the UART interrupt.
    "int-level": {
        "a_source_below_the_level_waits_until_the_level_is_lowered": [10],
        "the_level_di_holds_back_every_source_until_ei": [10],
        "the_level_ei_lets_the_lowest_priority_through": [10],
        "get_level_returns_what_was_set_in_a_task": [],
        "a_handler_sees_its_priority_and_leaves_the_level_it_found": [10],
    },
    # One completion for each interrupt that a case asks for, and in the last case
    # one for each byte.
    "serial": {
        "a_new_driver_has_the_initial_settings": [],
        "a_write_goes_out_in_order": [10],
        "a_read_waits_for_its_last_byte": [10] * 2,
        "the_rings_wrap_around": [10] * 12,
        "a_read_ends_at_its_limit_with_the_bytes_it_has": [10],
        "the_limit_starts_again_with_each_byte": [10] * 4,
        "a_write_ends_at_its_limit_with_a_full_ring": [10],
        "a_write_goes_on_when_the_ring_has_room": [10],
        "a_released_wait_ends_the_read": [10],
        "sending_does_not_extend_the_limit_of_a_read": [10] * 8,
        "receiving_does_not_extend_the_limit_of_a_write": [10] * 9,
        "a_byte_before_the_flag_is_cleared_is_read": [10],
        "a_byte_and_a_write_before_the_wait_end_the_read": [10],
        "a_size_of_0_counts": [10] * 2,
        "a_negative_size_is_refused": [],
        "a_full_receive_ring_keeps_the_oldest_bytes": [10],
        "a_second_request_of_a_direction_is_busy": [10],
        "the_errors_are_cleared_by_a_read": [10] * 2,
        "mode_and_speed_reach_the_uart": [],
        "attributes_refuse_what_they_cannot_do": [],
        "the_settings_outlast_a_close": [],
        "a_close_ends_a_read": [10],
        "a_close_ends_a_write": [],
        "a_close_ends_a_read_that_was_just_released": [],
        "a_close_waits_until_all_is_sent": [10],
        "a_new_speed_sees_late_that_all_is_sent": [],
        "a_close_waits_while_bytes_go_out": [10] * 4,
        "a_new_speed_waits_until_all_is_sent": [10],
        "a_new_speed_gives_up_when_no_byte_leaves": [10],
        "a_new_speed_waits_while_a_writer_fills_the_ring": [10] * 60,
        "a_mode_and_a_speed_of_two_tasks_are_both_set": [10],
        "a_close_ends_the_wait_of_a_new_speed": [],
        "a_close_that_ends_a_read_keeps_the_limit_of_a_write": [10],
        "a_close_that_ends_a_new_speed_keeps_the_limit_of_a_write": [10],
        "a_close_that_ends_a_write_keeps_the_limit_of_a_read": [10],
        "a_byte_in_the_uart_at_a_new_speed_is_received": [],
        "a_byte_sent_at_the_last_moment_delays_a_new_speed": [10] * 2,
        "a_close_gives_up_and_the_next_open_starts_empty": [10],
        "the_16550_gets_its_line_settings": [],
        "the_16550_reports_an_overrun_with_its_byte": [],
        "the_16550_keeps_a_byte_that_came_before_the_open": [10],
        "the_16550_sends_and_receives": [10] * 200,
    },
    # One completion for each period that ends while the timer runs. The stop
    # that drops a request leaves it in the PLIC, so one is served for nothing.
    "ptimer": {
        "a_one_shot_timer_calls_its_handler_once_after_its_period": [11],
        "a_cyclic_timer_keeps_its_phase_over_many_periods": [11] * 25,
        "a_cyclic_timer_calls_once_in_phase_in_each_of_1000_periods": [11] * 1000,
        "a_timer_with_a_very_short_period_is_not_lost": [11] * 40,
        "a_stopped_timer_keeps_its_count_and_calls_no_handler": [],
        "a_stop_drops_the_request_that_waits_for_interrupts": [11],
        "a_handler_held_back_for_periods_is_called_once_and_in_phase": [11, 11],
        "a_handler_longer_than_the_period_is_called_again_in_phase": [11, 11, 11],
        "a_handler_wakes_a_task_at_once": [11],
        "the_count_follows_the_time": [],
        "every_call_is_refused_in_a_handler": [11],
        "the_kernel_time_and_waits_go_on_beside_a_timer": [11] * 200,
    },
    # The UART interrupts a task that uses the FPU, once for each run of a case.
    # In the last one the RTC interrupts the handler of the UART.
    "fpu-interrupt": {
        "c_handler_without_switch": [10],
        "c_handler_with_switch": [10],
        "asm_handler_leaves_through_tk_ret_int": [10, 10],
        "asm_handler_leaves_directly": [10, 10],
        "nested_interrupt_keeps_registers": [11, 10] * 3,
    },
    "panic-isr-stack-asm": {
        "public_asm_return_with_broken_guard_stops": [10],
    },
}
EXPECTED_SETS.update(
    {f"interrupt-depth-{depth}": _depth_expected(depth) for depth in range(3, 8)}
)


EVENT = re.compile(r"addr (0x[0-9a-fA-F]+) value (0x[0-9a-fA-F]+) size (\d+)")


def parse_trace(lines, expected):
    seen = {}
    results = set()
    active_case = None
    uart_line = ""
    for line in lines:
        match = EVENT.search(line)
        if not match:
            continue
        address, value, size = int(match[1], 16), int(match[2], 16), int(match[3])
        if address == 0x10000000 and size == 4:
            uart_line += chr(value & 0xff)
            if "\n" in uart_line:
                *complete_lines, uart_line = uart_line.split("\n")
                for text in complete_lines:
                    if text.startswith("RUN "):
                        if active_case is not None:
                            raise RuntimeError(f"case {active_case} has no result")
                        active_case = text[4:]
                        if active_case not in expected or active_case in seen:
                            raise RuntimeError(f"unexpected or repeated case marker: {active_case}")
                        seen[active_case] = []
                    elif text.endswith(":PASS") or ":FAIL:" in text:
                        if active_case is None:
                            raise RuntimeError(f"result without an active case: {text}")
                        if f":{active_case}:FAIL:" in text:
                            raise RuntimeError(f"test case failed: {text}")
                        if not text.endswith(f":{active_case}:PASS"):
                            raise RuntimeError(f"result for another case: {text}")
                        results.add(active_case)
                        active_case = None
        elif address == 0x0C200004:
            if active_case is None:
                raise RuntimeError(f"unscoped PLIC EOI write: {value}")
            seen[active_case].append(value)

    if active_case is not None:
        raise RuntimeError(f"case {active_case} has no result")
    missing = expected.keys() - seen.keys()
    if missing:
        raise RuntimeError(f"trace did not reach cases: {sorted(missing)}")
    if results != expected.keys():
        raise RuntimeError(f"missing case results: {sorted(expected.keys() - results)}")
    for name, values in expected.items():
        if seen[name] != values:
            raise RuntimeError(f"{name}: EOI writes {seen[name]}, expected {values}")
    return seen


def self_test():
    expected = {"case-a": [10], "case-b": []}

    def uart(text):
        return [f"memory_region_ops_write addr 0x10000000 value 0x{ord(char):x} size 4" for char in text]

    def eoi(source=10):
        return f"memory_region_ops_write addr 0xc200004 value 0x{source:x} size 4"

    def trace_for(result="PASS", writes=(10,), include_b=True):
        trace = uart("RUN case-a\n") + [eoi(source) for source in writes]
        trace += uart(f"suite:1:case-a:{result}\n")
        if include_b:
            trace += uart("RUN case-b\n") + uart("suite:2:case-b:PASS\n")
        return trace

    valid = trace_for()
    assert parse_trace(valid, expected) == expected

    bad_traces = (
        [eoi()] + valid,  # orphan completion before RUN
        valid + [eoi()],  # completion after the last PASS
        uart("suite:1:case-a:PASS\n") + valid,  # result before RUN
        uart("RUN unknown\n"),  # unknown case
        uart("RUN case-a\nRUN case-a\n"),  # repeated case
        uart("RUN case-a\nsuite:1:case-b:PASS\n"),  # result for another case
        trace_for(writes=(10, 10)),  # extra completion
        trace_for(writes=()),  # missing completion
        trace_for(include_b=False),  # missing case
        trace_for(result="FAIL: broken"),  # failed result
        uart("RUN case-a\n") + [eoi()],  # missing result
    )
    for trace in bad_traces:
        try:
            parse_trace(trace, expected)
        except RuntimeError:
            continue
        raise AssertionError("malformed trace was accepted")

    assert split_expect(["--expect=interrupt-depth-3", "qemu", "-kernel", "x.elf"]) == (
        EXPECTED_SETS["interrupt-depth-3"],
        ["qemu", "-kernel", "x.elf"],
    )
    try:
        split_expect(["qemu", "-kernel", "x.elf"])
    except RuntimeError as error:
        assert "--expect" in str(error), error
    else:
        raise AssertionError("a command line without --expect= was accepted")
    for argv in (["--expect=unknown", "qemu", "-kernel", "x.elf"], ["--expect=", "qemu"]):
        try:
            split_expect(argv)
        except RuntimeError:
            continue
        raise AssertionError(f"bad expected set was accepted: {argv[0]}")
    expected_depths = {
        3: ([10, 10, 11], [10, 11, 10, 11]),
        4: ([10, 11, 11, 10], [10, 11, 10, 11, 10]),
        5: ([10, 11, 10, 10, 11], [10, 11, 10, 11, 10, 11]),
        6: ([10, 11, 10, 11, 11, 10], [10, 11, 10, 11, 10, 11, 10]),
        7: ([10, 11, 10, 11, 10, 10, 11], [10, 11, 10, 11, 10, 11, 10, 11]),
    }
    for depth, (chain, late) in expected_depths.items():
        cases = EXPECTED_SETS[f"interrupt-depth-{depth}"]
        assert set(cases) == set(DEPTH_CHAIN_CASES + DEPTH_LATE_CASES + DEPTH_TWO_LEVEL_CASES)
        assert all(cases[name] == [11, 10] for name in DEPTH_TWO_LEVEL_CASES)
        assert all(cases[name] == chain for name in DEPTH_CHAIN_CASES)
        assert all(cases[name] == late for name in DEPTH_LATE_CASES)
    for argv in (["--expect=interrupt"], ["--expect=interrupt", "qemu"], ["--expect=interrupt-depth-3"]):
        try:
            command_args(argv)
        except RuntimeError:
            continue
        raise AssertionError(f"bad command line was accepted: {argv}")
    print("trace parser self-test passed")


def split_expect(argv):
    """Takes the leading --expect=<set> off argv before QEMU's own arguments."""
    if not argv or not argv[0].startswith("--expect="):
        raise RuntimeError("the first argument must be --expect=SET")
    name = argv[0][len("--expect="):]
    if name not in EXPECTED_SETS:
        raise RuntimeError(f"unknown expected set: {name!r}")
    return EXPECTED_SETS[name], argv[1:]


def command_args(argv):
    """Validate the wrapper arguments after the expected-set flag."""
    expected, qemu_argv = split_expect(argv)
    if len(qemu_argv) < 3:
        raise RuntimeError("usage: check_interrupt_completion.py --expect=SET QEMU QEMU-OPTION ELF")
    return expected, qemu_argv


def check(qemu, qemu_args, elf, expected):
    with tempfile.TemporaryDirectory() as directory:
        trace = Path(directory) / "interrupt.trace"
        command = [
            qemu,
            *qemu_args[:-1],
            "-trace",
            f"enable=memory_region_ops_write,file={trace}",
            qemu_args[-1],
            str(elf),
        ]
        result = subprocess.run(command, capture_output=True, timeout=25)
        output = result.stdout.decode("utf-8", errors="replace")
        if result.returncode != 0:
            raise RuntimeError(f"QEMU exited {result.returncode}: {output}\n{result.stderr.decode(errors='replace')}")
        if ":FAIL:" in output or not trace.is_file():
            raise RuntimeError(f"interrupt suite failed or trace is missing: {output}")
        seen = parse_trace(trace.read_text(encoding="utf-8").splitlines(), expected)
        print(f"checked {len(seen)} passing interrupt cases and PLIC EOI writes")


if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["--self-test"]:
            self_test()
        else:
            expected, argv = command_args(sys.argv[1:])
            check(argv[0], argv[1:-1], argv[-1], expected)
    except (IndexError, OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
