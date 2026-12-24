// SPDX-License-Identifier: GPL-3.0-or-later
//
// The choices next to the document: who signs, where the signature goes, and
// the options. Together they make up the request to sign.

import { fitStamp, stampText } from './stamp.js';
import { formatDate, formatTime, t } from './texts.js';

const $ = id => document.getElementById(id);
const radios = name => [...document.getElementsByName(name)];
const chosen = name => radios(name).find(radio => radio.checked)?.value;
const typed = id => $(id).value.trim();

/** Of the files inside of the document. The rest becomes "…". */
const NAMES_SHOWN = 5;

/** Why a document cannot be signed. */
const obstacles = {
  'changes-forbidden': 'changesForbidden',
  ambiguous: 'ambiguous',
};

/** What to know about a Document of the API before signing it. */
function remarks({ obstacle, xfa, attachments }) {
  if (obstacle)
    return [t(obstacles[obstacle])];
  const names = attachments.slice(0, NAMES_SHOWN).map(name => name || '…');
  if (attachments.length > NAMES_SHOWN)
    names.push('…');
  return [
    ...(xfa ? [t('xfa')] : []),
    ...(names.length ? [t('attachments', { names: names.join(', ') })] : []),
  ];
}

/** Sends "change" whenever something else was chosen. */
export class Panel extends EventTarget {
  #viewer;
  #placement;
  #certificates = [];
  #preferredCertificate;

  constructor(viewer, placement) {
    super();
    this.#viewer = viewer;
    this.#placement = placement;
    viewer.addEventListener('view', () => this.#renderView());
    placement.addEventListener('change', () => {
      this.#renderPlace();
      this.dispatchEvent(new Event('change'));
    });

    for (const radio of radios('kind'))
      radio.addEventListener('change', () => { placement.kind = radio.value; });
    $('field').addEventListener('change', () => { placement.field = Number($('field').value); });
    $('map').addEventListener('click', () => placement.show());
    $('show-place').addEventListener('click', () => placement.show());
    $('move-here').addEventListener('click', () => {
      placement.moveToPage(viewer.current);
      placement.show();
    });
    $('certificate').addEventListener('input', () => this.#renderCertificate());
    for (const input of [$('reason'), $('location'), ...radios('format')])
      input.addEventListener('input', () => this.updateStamp());
    // Only narrow windows have this button; there the details start closed.
    $('toggle-details').addEventListener('click', ({ currentTarget }) => {
      currentTarget.ariaExpanded = currentTarget.ariaExpanded !== 'true';
    });
  }

  /**
   * Takes a document that the viewer has just opened. `saved` is what the
   * property of the same name returned earlier, but it comes from a file, so
   * it may be anything.
   */
  open(pdf, saved) {
    const words = value => (typeof value === 'string' ? value : '');
    $('reason').value = words(saved.reason);
    $('location').value = words(saved.location);
    const format = saved.format === 'pades' ? 'pades' : 'pkcs7';
    for (const radio of radios('format'))
      radio.checked = radio.value === format;
    $('options').open = Boolean(saved.reason || saved.location || format === 'pades');
    this.#preferredCertificate = saved.certificate;

    $('remarks').replaceChildren(...remarks(pdf).map(text => {
      const remark = document.createElement('p');
      remark.textContent = text;
      return remark;
    }));
    $('signatures').hidden = !pdf.signatures.length;
    $('signature-list').replaceChildren(...pdf.signatures.map(signatureItem));
    $('choices').hidden = $('copy-note').hidden = Boolean(pdf.obstacle);
    $('field-option').hidden = !pdf.fields.length;
    $('field').replaceChildren(...pdf.fields.map(({ name, page }, index) =>
      new Option(t('fieldChoice', { name, page: page + 1 }), index)));
    if (!pdf.obstacle)
      this.#placement.open(pdf.fields, saved);
    this.#showCertificates();
  }

  /** What to remember, for this document or the next. */
  get saved() {
    return {
      ...this.#placement.saved,
      certificate: this.certificate?.id ?? this.#preferredCertificate,
      reason: typed('reason'),
      location: typed('location'),
      format: chosen('format'),
    };
  }

  /** The certificates that vTOKEN has. Expired ones cannot be chosen. */
  set certificates(all) {
    const valid = all.filter(({ expired }) => !expired);
    if (JSON.stringify(valid) === JSON.stringify(this.#certificates))
      return;
    this.#preferredCertificate = this.certificate?.id ?? this.#preferredCertificate;
    this.#certificates = valid;
    this.#showCertificates();
  }

  get certificates() {
    return this.#certificates;
  }

  get certificate() {
    return this.#certificates.find(({ id }) => id === $('certificate').value);
  }

  /** A SignRequest for the API, with the time of now. */
  get request() {
    this.updateStamp();
    const { kind, page, rect, size } = this.#placement;
    const appearance = () => {
      // Broken into lines here, so that they are the same as in the preview.
      const { size: fontSize, lines } = fitStamp(this.#stamp, size);
      return { page, rect, text: lines.join('\n'), fontSize };
    };
    return {
      certificate: this.certificate.id,
      format: chosen('format'),
      reason: typed('reason'),
      location: typed('location'),
      field: kind === 'field' ? this.#placement.saved.field : null,
      appearance: kind === 'none' ? null : appearance(),
    };
  }

  get #stamp() {
    return stampText({
      name: this.certificate?.name ?? '…',
      reason: typed('reason'),
      location: typed('location'),
    });
  }

  updateStamp() {
    this.#placement.text = this.#stamp;
  }

  #showCertificates() {
    // Without a preference the one that is valid for longest.
    const best = this.#certificates.find(({ id }) => id === this.#preferredCertificate)
      ?? this.#certificates.toSorted((a, b) => b.notAfter.localeCompare(a.notAfter))[0];
    $('certificate').replaceChildren(...this.#certificates.map(({ id, label, notAfter }) =>
      new Option(t('certificateChoice', { label, date: formatDate(new Date(notAfter)) }), id, false, id === best.id)));
    $('identity').hidden = !best;
    $('certificate').hidden = this.#certificates.length < 2;
    $('certificate-name').hidden = this.#certificates.length > 1;
    this.#renderCertificate();
  }

  #renderCertificate() {
    const { name = '', notAfter } = this.certificate ?? {};
    $('certificate-name').textContent = name;
    $('certificate-date').textContent = notAfter ? t('validUntil', { date: formatDate(new Date(notAfter)) }) : '';
    this.updateStamp();
  }

  #renderPlace() {
    const { kind, field, page, rect } = this.#placement;
    for (const radio of radios('kind'))
      radio.checked = radio.value === kind;
    $('field').hidden = kind !== 'field' || $('field').length < 2;
    $('field').value = field;
    $('visible-place').hidden = kind === 'none';
    $('mouse-help').hidden = kind !== 'box';
    $('invisible-help').hidden = kind !== 'none';
    if (kind !== 'none') {
      const { pages } = this.#viewer;
      $('place-page').textContent = t('pageOf', { page: page + 1, count: pages.length });
      $('map').style.aspectRatio = pages[page].width / pages[page].height;
      const percent = fraction => `${fraction * 100}%`;
      Object.assign($('map-box').style, {
        left: percent(rect.x), top: percent(rect.y), width: percent(rect.width), height: percent(rect.height),
      });
    }
    this.#renderView();
  }

  /** What depends on the part of the document that is visible. */
  #renderView() {
    const { kind, page } = this.#placement;
    $('show-place').hidden = kind === 'none' || this.#placement.inView;
    $('move-here').hidden = kind !== 'box' || this.#viewer.current === page;
    $('move-here').textContent = t('moveHere', { page: this.#viewer.current + 1 });
  }
}

/** A list item about a Signature of the API. */
export function signatureItem({ signer, time, reason, location, status, coversWholeDocument }) {
  const item = $('signature-item').content.cloneNode(true).firstElementChild;
  const verdict = { valid: coversWholeDocument ? 'valid' : 'earlier', invalid: 'invalid' }[status] ?? 'unknown';
  item.classList.add(verdict);
  item.querySelector('use').setAttribute('href', `#icon-${verdict}`);
  const say = (name, text) => {
    item.querySelector(`.${name}`).textContent = text;
    item.querySelector(`.${name}`).hidden = !text;
  };
  say('who', signer || t('unknownSigner'));
  say('when', time ? formatTime(new Date(time)) : '');
  say('reason', reason ? t('stampReason', { reason }) : '');
  say('location', location ? t('stampLocation', { location }) : '');
  say('verdict', t(verdict));
  return item;
}
