// SPDX-License-Identifier: GPL-3.0-or-later
//
// Finds and reads PDFs in web pages.
//
// They are read by a script inside the page, not by a request from here. Only
// there is the request the page's own: it has its cookies, also in private
// windows, and the browser answers it from its cache. So a link that works only
// once can still be read. Usually that is what is on the screen. It can be
// another PDF if the site forbids to cache it, so that the browser asks again, or
// if the same address has been opened once more since. Nothing here can compare
// them, so the signing page tells the user to look again.
//
// A target is a document in the form that chrome.scripting takes. Once it has
// been found, everything here rejects with the Problem "left" when the user has
// closed the tab or gone to another page.

import { Problem } from './problem.js';

/**
 * Finds the PDF that the user sees in a tab. Undefined if there is none.
 * clickedUrl is the address of the frame whose context menu was used.
 */
export async function findPdf(tab, clickedUrl) {
  let frames;
  try {
    frames = await inject({ tabId: tab.id, allFrames: true }, lookAround);
  } catch (error) {
    // The browser hides the address of tabs that extensions may not enter:
    // blob: and data: pages, and local files unless the user allows them. All
    // of these can be a PDF. The browser's own pages cannot; they are hidden as
    // well, and only the text of the error tells them apart.
    if (tab.url === undefined && !error.message.includes('chrome://')) {
      throw new Problem('no-access');
    }
    return undefined;
  }

  const documents = frames
    .filter(({ result }) => result)
    .map(({ result, documentId }) => ({ ...result, target: { tabId: tab.id, documentIds: [documentId] } }));
  const clicked = documents.find(({ url }) => url === clickedUrl);
  if (clicked?.isPdf) {
    return clicked;
  }
  // Over its toolbar the PDF viewer gives its own address. Any other address
  // that is not among the documents is of a site we may not read.
  if (clickedUrl && !clicked && !clickedUrl.startsWith('chrome-extension:')) {
    throw new Problem('no-access');
  }
  const pdfs = documents.filter(({ isPdf }) => isPdf);
  const foreignPdfs = documents.reduce((sum, document) => sum + document.foreignPdfs, 0);
  if (pdfs.length === 0 && foreignPdfs > 0) {
    throw new Problem('no-access');
  }
  if (pdfs.length + foreignPdfs > 1) {
    throw new Problem('several');
  }
  return pdfs[0];
}

/** Runs in every document of the tab that we may read. */
function lookAround() {
  // Some pages keep PDFs in frames that they do not show, which have no size.
  const isShown = innerWidth > 0;

  // The browser does not tell us what a frame of another site shows. It is a PDF
  // if the page says so, by its type or address. Any other can be a video, a map
  // or a chat as well, and is passed over.
  const readable = Array.from({ length }, (_, index) => {
    try {
      return self[index].frameElement;
    } catch {
      return undefined;
    }
  });
  const foreignPdfs = [...document.querySelectorAll('iframe, frame, embed, object')].filter((element) => {
    const isPdf = element.type === 'application/pdf' ? /^https?:/ : /^https?:[^?#]*\.pdf(?:[;?#]|$)/i;
    return isPdf.test(element.src ?? element.data) && element.clientWidth > 0 && !readable.includes(element);
  });

  return {
    url: location.href,
    isPdf: isShown && document.contentType === 'application/pdf',
    foreignPdfs: isShown ? foreignPdfs.length : 0,
  };
}

/** The document in a frame. Undefined if it is of a site we may not read. */
export async function findFrame(tabId, frameId) {
  try {
    const [{ documentId }] = await inject({ tabId, frameIds: [frameId] }, () => {});
    return { tabId, documentIds: [documentId] };
  } catch {
    return undefined;
  }
}

/**
 * Ways to get the PDF in the tab, to be tried in turn. From the cache whatever
 * its age, because what the user sees can be old.
 */
export const SHOWN = [{ cache: 'only-if-cached', mode: 'same-origin' }, { cache: 'no-store' }];

/** Ways to get a PDF that the user has not opened. */
export const LINKED = [{ cache: 'default' }];

/**
 * Loads the PDF at url into the memory of the target page, for readLoaded().
 * Undefined if none of the ways leads to a PDF. The result is refetched if it
 * may differ from the one that the page shows.
 */
export async function loadPdf(target, url, ways) {
  const loaded = await runIn(target, load, url, ways);
  return loaded && { size: loaded.size, name: fileName(loaded), refetched: loaded.refetched };
}

/** A part of the loaded PDF, in base64. */
export function readLoaded(target, start, end) {
  return runIn(target, (from, to) => self.vtokenPdf.subarray(from, to).toBase64(), start, end);
}

export function forgetLoaded(target) {
  return runIn(target, () => delete self.vtokenPdf);
}

async function runIn(target, func, ...args) {
  try {
    const [{ result }] = await inject(target, func, ...args);
    return result;
  } catch {
    throw new Problem('left');
  }
}

function inject(target, func, ...args) {
  // Without waiting for the page, because some never finish loading.
  return chrome.scripting.executeScript({ target, func, args, injectImmediately: true });
}

/** Runs in the page. */
async function load(url, ways) {
  // When the server sent what the page shows. "Date" has whole seconds, and
  // clocks differ a little. Without a usable date it is better to warn, except
  // for blob: and data: addresses, which never have one and never change. A site
  // can lie about it, but whatever it sends, the signing page shows what is signed.
  const shownAt = performance.timeOrigin + (performance.getEntriesByType('navigation')[0]?.responseStart ?? 0);
  const isNewer = (response) => /^https?:/.test(response.url)
    && !(Date.parse(response.headers.get('date')) <= shownAt + 2000);

  for (const way of ways) {
    try {
      const response = await fetch(url, way);
      const bytes = new Uint8Array(await response.arrayBuffer());
      // Where PDF readers look for the header, too. A site that wants the user
      // to log in again answers with a web page.
      if (String.fromCharCode(...bytes.subarray(0, 1024)).includes('%PDF-')) {
        self.vtokenPdf = bytes;
        return {
          size: bytes.length,
          url: response.url,
          disposition: response.headers.get('content-disposition'),
          refetched: way.cache === 'no-store' || (way.cache === 'only-if-cached' && isNewer(response)),
        };
      }
    } catch (error) {
      console.info('vTOKEN could not load the PDF:', way.cache, error);
    }
  }
  return undefined;
}

/** The name the server gives the file, or else the last part of its address. */
function fileName({ url, disposition }) {
  const given =
    /(?:^|;)\s*filename\*\s*=\s*utf-8'[^']*'([^;]+)/i.exec(disposition ?? '') ??
    /(?:^|;)\s*filename\s*=\s*"?((?<=")[^"]*|[^;]+)/i.exec(disposition ?? '');
  const fromUrl = /^(blob|data):/.test(url) ? '' : new URL(url).pathname.split('/').pop();
  const name = decode(given?.[1] ?? fromUrl).trim() || 'document';
  return /\.pdf$/i.test(name) ? name : `${name}.pdf`;
}

/** Undoes percent encoding, and reads as UTF-8 what fetch() took for Latin-1. */
function decode(text) {
  const latin1 = text.replace(/%([0-9a-f]{2})/gi, (_, hex) => String.fromCharCode(parseInt(hex, 16)));
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(Uint8Array.from(latin1, (c) => c.charCodeAt(0)));
  } catch {
    return text;
  }
}
