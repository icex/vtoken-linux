// SPDX-License-Identifier: GPL-3.0-or-later
//
// The signing page: choose a document, place the signature, sign, get the
// signed copy. This file has the steps from one to the next; api.js talks to
// the server, viewer.js shows the pages, placement.js the signature on them,
// and panel.js the choices next to them.

import * as api from './api.js';
import { Panel, signatureItem } from './panel.js';
import { Placement } from './placement.js';
import { formatDate, formatSize, setLanguage, t, translatePage } from './texts.js';
import { connectToolbar } from './toolbar.js';
import { Viewer } from './viewer.js';

const LARGEST_FILE = 200 * 1024 * 1024;
/** How often to ask for the state when a certificate is there, and when not. */
const PACE_WHEN_READY = 25_000;
const PACE_WHEN_NOT = 1_500;
/** vtoken-sign starts the app; until it had time to, "not running" is no news. */
const APP_START = 6_000;
/** The longest time between the two clicks of a double click. */
const DOUBLE_CLICK = 500;

const $ = id => document.getElementById(id);
const pause = time => new Promise(resolve => setTimeout(resolve, time));

const viewer = new Viewer($('pages'), fetchPage);
const placement = new Placement(viewer, $('signature'));
const panel = new Panel(viewer, placement);
const alive = new Worker('/alive.js');

/** What /api/state said last. */
let state = { token: null, certificates: [] };
/** The document on display, as the API describes it. */
let pdf = null;
/** "review", "waiting" or "done". */
let step = 'review';
/** What happened last, to be said above the button for the next step. */
const NO_NEWS = { text: '', failed: false };
let news = NO_NEWS;
/** The sign-in window was opened from here. */
let signingIn = false;
/** Signing was asked for and only waits for the sign-in. */
let signAfterwards = false;
/** The app has certificates, but would not sign without a new sign-in. */
let signInLapsed = false;
/** How often the worker asks for the state, in milliseconds. */
let pace = null;
/** The signed copy: { name, size, url }. */
let copy = null;

connectToolbar(viewer);
start();

// ------------------------------------------------------- Coming and going

async function start() {
  setLanguage(navigator.language);
  translatePage();
  const code = location.hash.slice(1);
  history.replaceState(null, '', location.pathname);
  let first;
  try {
    if (code)
      await api.openSession(code);
    first = await api.getState();
  } catch {
    showExpired(code || !api.sessionKey() ? 'linkText' : 'expiredText');
    return;
  }
  setLanguage(first.language);
  translatePage();
  alive.addEventListener('message', ({ data }) => (data.lost ? serverLost() : receive(data.state)));
  receive(first);
  setTimeout(renderNextStep, APP_START);

  showDocument(state.document);
  if (state.fileProblem)
    showFileProblem(describeFileProblem(state.fileProblem));
  if (!$('workspace').hidden)
    await resumeSigning();
}

/** Changes a message only if it is another one, or screen readers would repeat it. */
function say(id, text) {
  if ($(id).textContent !== text)
    $(id).textContent = text;
}

/** Shows one <main> and tells screen readers what it is about. */
function showView(id) {
  for (const view of document.querySelectorAll('main'))
    view.hidden = view.id !== id;
  $(id).querySelector('h1[tabindex]')?.focus();
}

function showExpired(reason) {
  alive.terminate();
  $('expired-text').textContent = t(reason);
  document.title = t('expiredTitle');
  showView('expired');
}

function serverLost() {
  // Whoever has the signed copy does not need the server any more.
  if (!copy?.url)
    showExpired('expiredText');
}

/** Whether a request failed because the server is gone. If so, shows that. */
async function isOver(error) {
  // Browsers also break off requests when the network changes, so ask again.
  let { code } = error;
  for (const delay of [200, 1000, 2000]) {
    if (code !== 'unreachable')
      break;
    await pause(delay);
    code = await api.getState().then(() => 'interrupted', again => again.code);
  }
  const over = code === 'unreachable' || code === 'no-session';
  if (over)
    showExpired('expiredText');
  return over;
}

window.addEventListener('pagehide', () => {
  if (api.sessionKey())
    api.sayGoodbye().catch(() => {}); // There is nobody left to tell.
});

window.addEventListener('pageshow', ({ persisted }) => {
  // Back from the browser's memory: take back the goodbye at once.
  if (persisted)
    refresh();
});

// ------------------------------------------------------------- The document

const fileProblems = {
  'not-a-pdf': 'notPdf',
  'too-large': 'tooLarge',
  unreadable: 'unreadable',
  busy: 'busyElsewhere',
};
const describeFileProblem = ({ name, error }) => t(fileProblems[error] ?? 'cannotOpen', { name });

async function openFile(file) {
  $('opening-text').textContent = t('opening', { name: file.name });
  showView('opening');
  try {
    if (file.size > LARGEST_FILE)
      throw new api.ApiError('too-large');
    // A folder, or a file that is gone or forbidden. Without this it would
    // look as if the server did not answer.
    await file.slice(0, 1).arrayBuffer().catch(() => {
      throw new api.ApiError('unreadable');
    });
    showDocument(await api.putDocument(file));
  } catch (error) {
    if (await isOver(error))
      return;
    // The document before it may still be there.
    await refresh();
    showDocument(state.document);
    showFileProblem(describeFileProblem({ name: file.name, error: error.code }));
  }
}

/** Takes a Document from the API, or null to start over. */
function showDocument(next) {
  pdf = next;
  signingIn = signAfterwards = signInLapsed = false;
  showFileProblem('');
  $('password').value = $('password-problem').textContent = '';
  if (copy?.url)
    URL.revokeObjectURL(copy.url);
  copy = null;
  placement.close();
  viewer.close();
  setStep('review');
  if (!pdf) {
    document.title = t('startTitle');
    showView('start');
    return;
  }
  document.title = t('tabSign', { name: pdf.name });
  if (pdf.needsPassword) {
    $('password-text').textContent = t('passwordText', { name: pdf.name });
    showView('locked');
    $('password').focus();
    return;
  }
  $('name').textContent = $('name').title = pdf.name;
  showView('workspace');
  viewer.open(pdf.pages);
  panel.open(pdf, readDraft() ?? state.prefs);
  viewer.scroller.focus({ preventScroll: true, focusVisible: false });
}

function showFileProblem(text) {
  $('start-problem').textContent = text;
  news = { text, failed: Boolean(text) };
  renderNextStep();
}

async function fetchPage(...args) {
  try {
    return await api.getPage(pdf.id, ...args);
  } catch (error) {
    if (error.name !== 'AbortError')
      explainMissingPage(error);
    throw error;
  }
}

async function explainMissingPage(error) {
  // Whoever has signed only needs the signed copy, whatever happens elsewhere.
  if (!await isOver(error) && step === 'review')
    await isReplaced(error);
}

/**
 * Whether a request failed because the document on display is not the one that
 * the server has: a copy of this tab closed it or opened another one. If so,
 * shows what there is now.
 */
async function isReplaced({ code }) {
  if (code !== 'other-document' && code !== 'no-document')
    return false;
  await catchUp(() => t(state.document ? 'documentReplaced' : 'documentClosed'));
  return true;
}

/** Shows the document that the server has now, and what `explain` returns then. */
async function catchUp(explain) {
  try {
    receive(await api.getState());
    showDocument(state.document);
    showFileProblem(explain());
  } catch (error) {
    await isOver(error);
  }
}

/** The choices for the document on display, from before the page was reloaded. */
function readDraft() {
  const draft = JSON.parse(sessionStorage.getItem('draft'));
  return draft?.name === pdf.name && draft.size === pdf.size ? draft.saved : null;
}

panel.addEventListener('change', () => {
  const { name, size } = pdf;
  sessionStorage.setItem('draft', JSON.stringify({ name, size, saved: panel.saved }));
});

// The signature says what time it is.
setInterval(() => {
  if (!$('workspace').hidden && step === 'review')
    panel.updateStamp();
}, 5_000);

for (const button of document.querySelectorAll('.choose-file'))
  button.addEventListener('click', () => $('file').click());

$('file').addEventListener('change', ({ target }) => {
  const [file] = target.files;
  target.value = ''; // so that the same file can be chosen again
  if (file)
    openFile(file);
});

$('password-form').addEventListener('submit', async event => {
  event.preventDefault();
  $('password-problem').textContent = '';
  try {
    showDocument(await api.unlockDocument($('password').value));
  } catch (error) {
    if (await isOver(error))
      return;
    $('password-problem').textContent = t(error.code === 'wrong-password' ? 'wrongPassword' : 'cannotOpen', pdf);
    $('password').select();
  }
});

const mayOpenFile = () => step !== 'waiting' && document.querySelector('main:not([hidden], #opening, #expired)');
const holdsFiles = event => event.dataTransfer.types.includes('Files');

// Whenever something else comes under the pointer there is a "dragenter" instead
// of a "dragover". A drop at that moment also belongs to us, or the browser
// would open the file itself, in place of this page.
for (const type of ['dragenter', 'dragover']) {
  window.addEventListener(type, event => {
    if (!holdsFiles(event))
      return;
    event.preventDefault();
    event.dataTransfer.dropEffect = mayOpenFile() ? 'copy' : 'none';
    $('drop').hidden = !mayOpenFile();
  });
}

window.addEventListener('dragleave', ({ relatedTarget }) => {
  if (!relatedTarget) // out of the window
    $('drop').hidden = true;
});

window.addEventListener('drop', event => {
  if (!holdsFiles(event))
    return;
  event.preventDefault();
  $('drop').hidden = true;
  const { files } = event.dataTransfer;
  if (!mayOpenFile())
    return;
  if (files.length === 1)
    openFile(files[0]);
  else
    showFileProblem(t('severalFiles'));
});

// ------------------------------------------------------------------ The app

function receive(next) {
  const couldSign = Boolean(panel.certificate);
  state = next;
  panel.certificates = state.certificates;
  const canSign = Boolean(panel.certificate);

  const wanted = canSign ? PACE_WHEN_READY : PACE_WHEN_NOT;
  if (wanted !== pace) {
    pace = wanted;
    alive.postMessage({ key: api.sessionKey(), interval: pace });
  }

  if (canSign && !couldSign) {
    const goOn = signingIn && signAfterwards;
    news = NO_NEWS;
    signingIn = signAfterwards = false;
    if (goOn) {
      sign();
      return;
    }
  }
  renderNextStep();
}

/** Asks for the state now. If that fails, the last answer stays. */
async function refresh() {
  try {
    receive(await api.getState());
  } catch (error) {
    await isOver(error);
  }
}

/** The button below the details: what it does, and what to say above it. */
function nextStep() {
  if (pdf?.obstacle)
    return { button: 'sign' };
  const signIn = { button: 'signInButton', action: openSignInWindow };
  if (state.certificates.length && !panel.certificate) {
    const latest = state.certificates.map(({ notAfter }) => notAfter).sort().at(-1);
    return { notice: t('expired', { date: formatDate(new Date(latest)) }), ...signIn };
  }
  if (panel.certificate) {
    if (!signInLapsed)
      return { button: 'sign', action: sign };
    // The app does not say when a lapsed sign-in has been renewed.
    return signingIn
      ? { notice: t('afterSignIn'), button: 'sign', action: sign }
      : { notice: t('signInAgain'), ...signIn };
  }
  if (signingIn)
    return { notice: t('waitingForSignIn'), button: 'openWindowAgain', action: openSignInWindow, minor: true };
  if (state.token !== 'not-running')
    return { notice: t('signedOut'), ...signIn };
  if (performance.now() < APP_START)
    return { notice: t('appStarting'), button: 'sign' };
  return { notice: t('notRunning'), button: 'startButton', action: openSignInWindow };
}

function renderNextStep() {
  const { notice, button, action, minor = false } = nextStep();
  say('notice', news.text || notice || '');
  $('notice').classList.toggle('problem', news.failed);
  $('next-step').textContent = t(button);
  $('next-step').disabled = !action;
  $('next-step').classList.toggle('primary', !minor);
}

$('next-step').addEventListener('click', () => nextStep().action());

async function openSignInWindow() {
  news = NO_NEWS;
  try {
    await api.openSignInWindow();
    signingIn = true;
  } catch (error) {
    if (await isOver(error))
      return;
    news = { text: t('appNotOpened'), failed: true };
  }
  renderNextStep();
}

// ------------------------------------------------------------------ Signing

const failures = {
  refused: 'refused',
  busy: 'busy',
  unreachable: 'interrupted',
  'not-running': 'appStopped',
  'unsupported-form': 'unsupportedForm',
  incomplete: 'incomplete',
  altered: 'altered',
  'write-failed': 'writeFailed',
};

function setStep(next) {
  step = next;
  for (const name of ['review', 'waiting', 'done'])
    $(name).hidden = name !== step;
  $('open-another').disabled = step === 'waiting';
  placement.locked = step !== 'review';
  if (step !== 'review')
    $(step).querySelector('h2').focus();
}

async function sign() {
  news = NO_NEWS;
  signInLapsed = signingIn = false;
  setStep('waiting');
  $('cancel').disabled = true;
  document.title = t('tabWaiting');
  placement.show();
  try {
    await api.startSigning({ document: pdf.id, ...panel.request });
  } catch (error) {
    if (!await isOver(error) && !await isReplaced(error))
      await signingFailed(error.code);
    return;
  }
  // These are only for convenience; the signature does not depend on them.
  const { page, ...prefs } = panel.saved;
  state.prefs = prefs;
  api.savePrefs(prefs).catch(({ code }) => console.warn('The preferences were not saved:', code));
  await finishSigning();
}

/** After a reload, a signature may be under way or already made. */
async function resumeSigning() {
  let signing;
  try {
    signing = await api.getSigning();
  } catch (error) {
    await isOver(error);
    return;
  }
  if (signing.state === 'working') {
    setStep('waiting');
    document.title = t('tabWaiting');
    placement.show();
    await finishSigning();
  } else if (signing.state === 'done') {
    showCopy(signing.result, 'copyReady');
  }
}

async function finishSigning() {
  // Many people double-click on everything. In a small window the second click
  // on "Sign" would hit "Cancel".
  await pause(DOUBLE_CLICK);
  $('cancel').disabled = false;
  const signing = await signingEnded();
  if (signing?.state === 'done') {
    showCopy(signing.result, 'downloadStarted');
    await download();
  } else if (signing?.state === 'failed') {
    await signingFailed(signing.error, signing.page);
  } else if (signing) {
    await copyIsGone();
  }
}

/** For when another tab has closed or replaced the document too early. */
async function copyIsGone() {
  const { name } = pdf;
  await catchUp(() => t('copyGone', { name }));
}

/** Resolves with the final SignStatus, or with null if the server is gone. */
async function signingEnded() {
  for (;; await pause(700)) {
    try {
      const signing = await api.getSigning();
      if (signing.state !== 'working')
        return signing;
    } catch (error) {
      if (await isOver(error))
        return null;
    }
  }
}

$('cancel').addEventListener('click', async () => {
  $('cancel').disabled = true;
  try {
    await api.cancelSigning();
    // finishSigning() is still asking and will notice.
  } catch (error) {
    $('cancel').disabled = false;
    await isOver(error);
  }
});

/** `page` is the one that could not be drawn reliably, counted from 0. */
async function signingFailed(code, page) {
  document.title = t('tabSign', { name: pdf.name });
  setStep('review');
  await refresh(); // The app may have fewer certificates now, or be gone.
  signInLapsed = code === 'sign-in-required';
  signAfterwards = code === 'sign-in-required' || code === 'not-running';
  news = signingNews(code, page);
  renderNextStep();
  $('next-step').focus();
}

function signingNews(code, page) {
  if (code === 'cancelled')
    return { text: t('cancelled'), failed: false };
  if (code === 'sign-in-required')
    return NO_NEWS; // The next step says it all.
  if (code === 'certificate-gone' || code === 'unknown-certificate') {
    if (!panel.certificate)
      return NO_NEWS;
    return { text: t(panel.certificates.length > 1 ? 'chooseCertificate' : 'certificateChanged'), failed: true };
  }
  return { text: t(failures[code] ?? 'internal', { page: page + 1 }), failed: true };
}

// --------------------------------------------------------------- The result

/** Shows what was signed. `delivery` is the text about how the copy gets to the user. */
function showCopy({ name, size, savedTo, signature }, delivery) {
  copy = { name, size: formatSize(size), url: null };
  document.title = t('tabDone', { name: pdf.name });
  say('delivery', t(delivery, copy));
  $('new-signature').replaceChildren(signatureItem(signature));
  $('download').textContent = t('download');
  $('save').hidden = !pdf.canSaveNextToOriginal || Boolean(savedTo);
  $('save-result').textContent = savedTo ? t('savedTo', { path: savedTo }) : '';
  setStep('done');
  placement.show();
}

async function download() {
  const wanted = copy;
  try {
    wanted.url ??= URL.createObjectURL(await api.getResult());
  } catch (error) {
    if (copy !== wanted || await isOver(error))
      return;
    if (error.code === 'no-result')
      await copyIsGone();
    else
      say('delivery', t('downloadFailed', copy));
    return;
  }
  if (copy !== wanted) // Another document was opened while this one was on its way.
    return;
  const link = document.createElement('a');
  link.href = copy.url;
  link.download = copy.name;
  link.click();
  say('delivery', t('downloadStarted', copy));
  $('download').textContent = t('downloadAgain');
}

$('download').addEventListener('click', download);

$('save').addEventListener('click', async () => {
  try {
    const { path } = await api.saveResult();
    $('save').hidden = true;
    $('save-result').textContent = t('savedTo', { path });
  } catch (error) {
    // Without the server, the copy that was fetched can still be downloaded.
    if (copy.url || !await isOver(error))
      $('save-result').textContent = t('saveFailed');
  }
});

$('sign-another').addEventListener('click', async () => {
  // The other way round, pages could still be asked for after the server has
  // closed the document.
  showDocument(null);
  try {
    await api.closeDocument();
  } catch (error) {
    await isOver(error);
  }
});
