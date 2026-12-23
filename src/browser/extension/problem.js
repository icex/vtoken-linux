// SPDX-License-Identifier: GPL-3.0-or-later

/**
 * A reason to tell the user why there is no signing page. The code is an error
 * of vtoken-browser-host or one of ours; its text is in _locales, under
 * "problem_" and the code with "_" for "-".
 *
 * Only "left" has no text: closing or leaving a page ends whatever is loading
 * there, and nobody expects a word about it.
 */
export class Problem extends Error {
  constructor(code) {
    super(code);
    this.code = code;
  }
}
