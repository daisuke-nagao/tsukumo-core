/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

SECTIONS {
  .build_id : { regression_build_id = .; KEEP(*(.note.gnu.build-id)) }
} INSERT AFTER .text;
