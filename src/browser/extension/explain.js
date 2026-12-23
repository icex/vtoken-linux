// SPDX-License-Identifier: GPL-3.0-or-later
//
// Says why there is no signing page. The address carries the code of the
// problem and the id of the tab with the PDF.

const parameters = new URLSearchParams(location.search);
const problem = parameters.get('problem');

/** With these the PDF can still be signed once the user has it as a file. */
const signableAsFile = ['no-access', 'not-again', 'link', 'unreadable'];

document.documentElement.lang = chrome.i18n.getUILanguage();
document.title = chrome.i18n.getMessage('problem_title');
document.querySelector('h1').textContent = document.title;
document.querySelector('p').textContent =
  chrome.i18n.getMessage(`problem_${problem.replaceAll('-', '_')}`) ||
  chrome.i18n.getMessage('problem_cannot_start');

const button = document.querySelector('button');
button.textContent = chrome.i18n.getMessage('open_page');
button.hidden = !signableAsFile.includes(problem);
button.addEventListener('click', async () => {
  await chrome.runtime.sendMessage({ tabId: Number(parameters.get('tab')) });
  window.close();
});
