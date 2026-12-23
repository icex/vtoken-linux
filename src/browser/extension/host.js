// SPDX-License-Identifier: GPL-3.0-or-later

import { Problem } from './problem.js';

/**
 * A request to vtoken-browser-host, the program that starts the signing page.
 *
 * Open it before reading a PDF, so that the user hears at once if this browser
 * is not connected to vTOKEN. While it is open, the browser does not stop the
 * service worker, which it does otherwise when nothing happens for 30 seconds.
 */
export class SigningHost {
  #port = chrome.runtime.connectNative('local.vtoken.sign');

  /** The address of the signing page; rejects with a Problem. */
  answer = new Promise((resolve, reject) => {
    this.#port.onMessage.addListener((message) => {
      if (message.type === 'page') {
        resolve(message.url);
      } else {
        reject(new Problem(message.error));
      }
    });
    this.#port.onDisconnect.addListener(() => {
      const reason = chrome.runtime.lastError.message;
      console.warn('vtoken-browser-host:', reason);
      // Otherwise it was not found or not allowed: the browser was never
      // connected to vTOKEN, or vTOKEN has been removed.
      const hasRun = /has exited|communicating/.test(reason);
      reject(new Problem(hasRun ? 'cannot-start' : 'no-host'));
    });
  });

  send(message) {
    this.#port.postMessage(message);
  }

  close() {
    this.#port.disconnect();
  }
}
