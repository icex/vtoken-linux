// SPDX-License-Identifier: GPL-3.0-or-later
//
// A worker that keeps asking vtoken-sign for its state. That tells the server
// that the page is still open, and the page what changed in the app. It is a
// worker because browsers stop the timers of background tabs for a minute at a
// time, but not those of workers.
//
// Send { key, interval }; every answer is posted back as { state }, or as
// { lost: true } once the server has not answered twice in a row.

let timer;
let failures = 0;

onmessage = ({ data }) => {
  clearInterval(timer);
  timer = setInterval(ask, data.interval, data.key);
  ask(data.key);
};

async function ask(key) {
  try {
    const response = await fetch('/api/state', { headers: { 'X-VToken-Key': key } });
    if (!response.ok)
      throw new Error(response.statusText);
    postMessage({ state: await response.json() });
    failures = 0;
  } catch {
    failures += 1;
    if (failures > 1)
      postMessage({ lost: true });
  }
}
