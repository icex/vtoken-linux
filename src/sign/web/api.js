// SPDX-License-Identifier: GPL-3.0-or-later
//
// The HTTP API of vtoken-sign, see docs/design.md. Every function throws an
// ApiError when the answer is not a success.

export class ApiError extends Error {
  /**
   * `code` is the server's error code, or one of our own:
   * "unreachable" when there was no answer, "no-session" when the server does
   * not know our key.
   */
  constructor(code) {
    super(code);
    this.code = code;
  }
}

// Kept for this tab only, so that reloading the page works.
let key = sessionStorage.getItem('key');

async function request(method, path, { json, body = json && JSON.stringify(json), signal, keepalive } = {}) {
  const headers = { 'X-VToken-Key': key ?? '' };
  if (json)
    headers['Content-Type'] = 'application/json';
  let response;
  try {
    response = await fetch(path, { method, headers, body, signal, keepalive });
  } catch (error) {
    if (error.name === 'AbortError')
      throw error;
    throw new ApiError('unreachable');
  }
  if (response.ok)
    return response;
  const code = (await response.json().catch(() => null))?.error ?? 'internal';
  const aboutKey = response.status === 401
    || (response.status === 403 && code !== 'bad-code' && code !== 'wrong-password');
  throw new ApiError(aboutKey ? 'no-session' : code);
}

const ask = async (...args) => (await request(...args)).json();

/** Exchanges the launch code from the address for the session key. */
export async function openSession(code) {
  ({ key } = await ask('POST', '/api/session', { json: { code } }));
  sessionStorage.setItem('key', key);
}

export const sessionKey = () => key;

export const getState = () => ask('GET', '/api/state');

export const putDocument = file => ask('PUT', `/api/document?name=${encodeURIComponent(file.name)}`, { body: file });

export const unlockDocument = password => ask('POST', '/api/document/password', { json: { password } });

export const closeDocument = () => request('DELETE', '/api/document');

export const getPage = async (documentId, index, width, signal) =>
  (await request('GET', `/api/pages/${index}?document=${documentId}&width=${width}`, { signal })).blob();

export const startSigning = signRequest => request('POST', '/api/sign', { json: signRequest });

export const getSigning = () => ask('GET', '/api/sign');

export const cancelSigning = () => request('DELETE', '/api/sign');

export const getResult = async () => (await request('GET', '/api/result')).blob();

export const saveResult = () => ask('POST', '/api/result/save');

export const savePrefs = prefs => request('PUT', '/api/prefs', { json: prefs });

export const openSignInWindow = () => request('POST', '/api/app', { json: { action: 'sign-in' } });

/** For when the page goes away: the browser finishes this request without it. */
export const sayGoodbye = () => request('POST', '/api/bye', { keepalive: true });
