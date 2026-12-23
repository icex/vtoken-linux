// SPDX-License-Identifier: GPL-3.0-or-later
//
// Takes the PDF in the current tab to the signing page of vTOKEN.

import { SigningHost } from './host.js';
import { LINKED, SHOWN, findFrame, findPdf, forgetLoaded, loadPdf, readLoaded } from './pdf.js';
import { Problem } from './problem.js';

/** The version this file belongs to: always the one in manifest.json. */
const VERSION = '0.1.0';

/** The most that vtoken-browser-host and the signing page accept. */
const MAX_SIZE = 200 * 1024 * 1024;

/** The most that goes into one message to vtoken-browser-host. */
const CHUNK_SIZE = 512 * 1024;

// When vTOKEN has been updated, the browser reads the new manifest but goes on
// with its copy of the old worker until the extension is loaded again.
if (chrome.runtime.getManifest().version !== VERSION) {
  chrome.runtime.reload();
}

chrome.runtime.onInstalled.addListener(createMenus);
// At every start of the browser, because its language may have changed. This
// also brings the check above before the user's first click.
chrome.runtime.onStartup.addListener(createMenus);

async function createMenus() {
  await chrome.contextMenus.removeAll();
  // The browser's PDF viewer is made of frames, and over a PDF only entries for
  // frames show up. Entries for pages show up on every web site instead.
  chrome.contextMenus.create({
    id: 'pdf',
    title: chrome.i18n.getMessage('sign_pdf'),
    contexts: ['frame'],
  });
  chrome.contextMenus.create({
    id: 'link',
    title: chrome.i18n.getMessage('sign_link'),
    contexts: ['link'],
    targetUrlPatterns: ['*://*/*.pdf*', '*://*/*.PDF*'],
  });
}

chrome.action.onClicked.addListener((tab) => {
  sign(tab, (host) => sendOpenPdf(host, tab));
});

chrome.contextMenus.onClicked.addListener((info, tab) => {
  sign(tab, (host) =>
    info.menuItemId === 'link' ? sendLinkedPdf(host, tab, info) : sendOpenPdf(host, tab, info.frameUrl),
  );
});

// From explain.js: the user goes on without the PDF.
chrome.runtime.onMessage.addListener(({ tabId }) => {
  sign({ id: tabId }, (host) => host.send({ type: 'open' }));
});

/** Tabs with a request under way; another click there changes nothing. */
const busy = new Set();

/** Opens the signing page next to the tab, with what send() gives the host. */
async function sign(tab, send) {
  if (busy.has(tab.id)) {
    return;
  }
  busy.add(tab.id);
  setBadge(tab, '…');
  const host = new SigningHost();
  try {
    await Promise.race([host.answer, send(host)]);
    await openNextTo(tab, await host.answer);
  } catch (error) {
    if (error.code !== 'left') {
      await explain(tab, error);
    }
  } finally {
    host.close();
    setBadge(tab, '');
    busy.delete(tab.id);
  }
}

async function sendOpenPdf(host, tab, clickedUrl) {
  const pdf = await findPdf(tab, clickedUrl);
  if (!pdf) {
    host.send({ type: 'open' });
  } else if (pdf.url.startsWith('file:')) {
    host.send({ type: 'file', path: localPath(pdf.url) });
  } else {
    await sendPdf(host, pdf.target, pdf.url, SHOWN, 'not-again');
  }
}

function localPath(url) {
  try {
    return decodeURIComponent(new URL(url).pathname);
  } catch {
    throw new Problem('unreadable'); // a name in an encoding from before UTF-8
  }
}

async function sendLinkedPdf(host, tab, { linkUrl, frameId }) {
  // The click lets us read the site in the tab, so this works for links within
  // that site, and not from frames of another one.
  const target = await findFrame(tab.id, frameId);
  if (!target) {
    throw new Problem('link');
  }
  await sendPdf(host, target, linkUrl, LINKED, 'link');
}

/** otherwise is the code of the Problem when there is no PDF at url. */
async function sendPdf(host, target, url, ways, otherwise) {
  try {
    const pdf = await loadPdf(target, url, ways);
    if (!pdf) {
      throw new Problem(otherwise);
    }
    if (pdf.size > MAX_SIZE) {
      throw new Problem('too-large');
    }
    host.send({ type: 'begin', name: pdf.name, size: pdf.size, refetched: pdf.refetched });
    for (let start = 0; start < pdf.size; start += CHUNK_SIZE) {
      host.send({ type: 'data', base64: await readLoaded(target, start, start + CHUNK_SIZE) });
    }
    host.send({ type: 'end' });
  } finally {
    // If the user has left the page, this throws, and replaces what looked like
    // a problem with the site.
    await forgetLoaded(target);
  }
}

/** Shows why there is no signing page, in a small window at our button. */
async function explain(tab, error) {
  if (!(error instanceof Problem)) {
    console.error(error);
  }
  const code = error instanceof Problem ? error.code : 'cannot-start';
  const page = `explain.html?problem=${code}&tab=${tab.id}`;
  try {
    await chrome.action.setPopup({ tabId: tab.id, popup: page });
    await chrome.action.openPopup({ windowId: tab.windowId });
  } catch {
    // The user is in another tab or window by now, or the window has no toolbar.
    await openNextTo(tab, chrome.runtime.getURL(page));
  }
  // The next click on the button is to sign again, not to repeat this. Fails
  // only if the tab has been closed.
  chrome.action.setPopup({ tabId: tab.id, popup: '' }).catch(() => {});
}

async function openNextTo(tab, url) {
  // Asked again, because by now the tab can have been moved or closed.
  const { id, index, windowId } = await chrome.tabs.get(tab.id).catch(() => ({}));
  await chrome.tabs.create(id ? { url, windowId, index: index + 1, openerTabId: id } : { url });
}

function setBadge(tab, text) {
  // Fails only if the tab has been closed.
  chrome.action.setBadgeText({ tabId: tab.id, text }).catch(() => {});
}
