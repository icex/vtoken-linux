// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the signature goes: into a box that can be moved and resized with the
// mouse, a finger or the keyboard, into an empty signature field that the
// document brings along, or nowhere visible.
//
// Lengths are in points, measured from the top left corner of the page.

import { drawStamp, leastHeight } from './stamp.js';
import { t } from './texts.js';

/** About a centimetre away from the bottom right corner. */
const PRESET = { width: 180, height: 44, right: 28, bottom: 28 };
const LEAST_WIDTH = 60;
const STEP = 6;
const SMALL_STEP = 1;
/** Smaller fields can be chosen from the list, but nobody could see or click them on the page. */
const LEAST_FIELD = 4;
/** Dragging this close to the edge of the window, in pixels, scrolls. */
const SCROLL_ZONE = 48;

const clamp = (value, least, most) => Math.max(least, Math.min(value, most));

/**
 * The size of a box and its distance from the nearest edges of the page. In
 * this form a box keeps its place on a page of another size.
 */
function describe({ x, y, width, height }, page) {
  const right = page.width - x - width;
  const bottom = page.height - y - height;
  return { width, height, ...(x < right ? { left: x } : { right }), ...(y < bottom ? { top: y } : { bottom }) };
}

function resolve({ width, height, left, right, top, bottom }, page) {
  return { width, height, x: left ?? page.width - right - width, y: top ?? page.height - bottom - height };
}

/** From a position in the window to one on the page. */
function onPage(page, { x, y }) {
  const origin = page.element.getBoundingClientRect();
  const scale = origin.width / page.width;
  return { x: (x - origin.x) / scale, y: (y - origin.y) / scale };
}

/** Preferences come from a file, so they may be anything. */
function isBox(box) {
  const known = value => Number.isFinite(value);
  return known(box?.width) && known(box.height) && (known(box.left) || known(box.right))
    && (known(box.top) || known(box.bottom));
}

/** Sends "change" whenever the place, or the kind of place, is another one. */
export class Placement extends EventTarget {
  #viewer;
  #box;
  #fields = [];
  #kind = 'box';
  #field = 0;
  #page = 0;
  #rect = null;
  #text = '';
  #locked = false;

  /** `box` is the element that is shown on the page. */
  constructor(viewer, box) {
    super();
    this.#viewer = viewer;
    this.#box = box;
    box.addEventListener('pointerdown', event => this.#startDragging(event));
    box.addEventListener('keydown', event => this.#pressKey(event));
  }

  /**
   * For a document that the viewer has just opened. `saved` is what the
   * property of the same name returned earlier, perhaps for another document.
   */
  open(fields, saved) {
    this.#fields = fields.map((field, index) => this.#addField(field, index));
    this.#field = Math.max(0, fields.findIndex(({ name }) => name === saved.field));
    this.#kind = ['none', ...(fields.length ? ['field'] : [])].includes(saved.kind) ? saved.kind : 'box';
    const { pages } = this.#viewer;
    const isUsable = index => Number.isInteger(index) && pages[index]?.damaged === false;
    this.#page = isUsable(saved.page) ? saved.page : pages.findLastIndex((_, index) => isUsable(index));
    this.#rect = resolve(isBox(saved.box) ? saved.box : PRESET, pages[this.#page]);
    this.#place(this.#page, this.#rect);
  }

  /** For when no document is on display any more. */
  close() {
    this.#rect = null;
    this.#fields = [];
    this.#kind = 'box';
  }

  get saved() {
    return {
      kind: this.#kind,
      field: this.#fields[this.#field]?.name,
      page: this.#page,
      box: describe(this.#rect, this.#viewer.pages[this.#page]),
    };
  }

  /** "box", "field" or "none". */
  get kind() {
    return this.#kind;
  }

  set kind(kind) {
    this.#kind = kind;
    this.#update();
  }

  /** Index of the field in use. */
  get field() {
    return this.#field;
  }

  set field(index) {
    this.#field = index;
    this.kind = 'field';
  }

  /** The page of the signature, or null if it is not visible. */
  get page() {
    return { box: this.#page, field: this.#fields[this.#field]?.page, none: null }[this.#kind];
  }

  /** Its size in points, or null. If its text is turned, this is the size before that. */
  get size() {
    return { box: this.#rect, field: this.#fields[this.#field]?.size, none: null }[this.#kind];
  }

  /** Its rectangle in fractions of the page, as the API wants it, or null. */
  get rect() {
    if (this.#kind !== 'box')
      return this.#kind === 'field' ? this.#fields[this.#field].rect : null;
    const page = this.#viewer.pages[this.#page];
    // Rounded so that the sum of position and size never exceeds 1.
    const round = value => Math.round(value * 1e5) / 1e5;
    const x = round(this.#rect.x / page.width);
    const y = round(this.#rect.y / page.height);
    return {
      x,
      y,
      width: Math.min(round(this.#rect.width / page.width), round(1 - x)),
      height: Math.min(round(this.#rect.height / page.height), round(1 - y)),
    };
  }

  /** What the signature will say. */
  set text(text) {
    this.#text = text;
    if (this.#rect)
      this.#place(this.#page, this.#rect);
  }

  /** While signing, the place is fixed. */
  set locked(locked) {
    this.#locked = locked;
    this.#update();
  }

  moveToPage(index) {
    const { pages } = this.#viewer;
    const page = clamp(index, 0, pages.length - 1);
    this.#kind = 'box';
    this.#place(page, resolve(describe(this.#rect, pages[this.#page]), pages[page]));
  }

  get #element() {
    return this.#kind === 'field' ? this.#fields[this.#field].element : this.#box;
  }

  /** Whether all of the signature is in the visible part of the document. */
  get inView() {
    const inner = this.#element.getBoundingClientRect();
    const outer = this.#viewer.scroller.getBoundingClientRect();
    return inner.top >= outer.top && inner.bottom <= outer.bottom
      && inner.left >= outer.left && inner.right <= outer.right;
  }

  /** Scrolls to the signature and draws the eye to it. */
  show() {
    this.#element.scrollIntoView({ block: 'center', inline: 'center' });
    if (!matchMedia('(prefers-reduced-motion: reduce)').matches)
      this.#element.animate({ outline: ['16px solid #007fff80', '0 solid #007fff00'], outlineOffset: [0, 0] }, 700);
  }

  #addField({ name, page: index, rect, rotation }, position) {
    const page = this.#viewer.pages[index];
    const [across, down] = [rect.width * page.width, rect.height * page.height];
    const size = rotation % 180 ? { width: down, height: across } : { width: across, height: down };
    const element = document.createElement('button');
    element.type = 'button';
    element.className = 'field';
    element.ariaLabel = t('fieldOnPage', { name, page: index + 1 });
    const stamp = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    stamp.ariaHidden = true;
    const label = document.createElement('span');
    label.textContent = t('signHere');
    element.append(stamp, label);
    this.#position(element, rect);
    element.addEventListener('click', () => {
      if (!this.#locked)
        this.field = position;
    });
    if (Math.min(size.width, size.height) < LEAST_FIELD)
      element.style.visibility = 'hidden';
    page.element.append(element);
    return { name, page: index, rect, rotation, size, element };
  }

  #position(element, { x, y, width, height }) {
    const percent = fraction => `${fraction * 100}%`;
    Object.assign(element.style,
      { left: percent(x), top: percent(y), width: percent(width), height: percent(height) });
  }

  /** Puts the box there, as far as the page and the text allow. */
  #place(index, rect) {
    const page = this.#viewer.pages[index];
    const width = clamp(rect.width, Math.min(LEAST_WIDTH, page.width), page.width);
    const height = clamp(rect.height, Math.min(leastHeight(this.#text, width), page.height), page.height);
    this.#page = index;
    this.#rect = {
      x: clamp(rect.x, 0, page.width - width),
      y: clamp(rect.y, 0, page.height - height),
      width,
      height,
    };
    this.#update();
  }

  #update() {
    if (!this.#rect)
      return;
    const page = this.#viewer.pages[this.#page];
    if (this.#box.parentNode !== page.element) {
      const focused = this.#box === document.activeElement;
      page.element.append(this.#box);
      if (focused)
        this.#box.focus({ preventScroll: true });
    }
    const { x, y, width, height } = this.#rect;
    this.#position(this.#box,
      { x: x / page.width, y: y / page.height, width: width / page.width, height: height / page.height });
    this.#box.hidden = this.#kind !== 'box';
    this.#box.tabIndex = this.#locked ? -1 : 0;
    this.#box.classList.toggle('locked', this.#locked);
    this.#box.ariaLabel = t('boxOnPage', { page: this.#page + 1 });
    drawStamp(this.#box.querySelector('svg'), this.#text, this.#rect);

    this.#fields.forEach(({ element, size, rotation }, index) => {
      const chosen = this.#kind === 'field' && index === this.#field;
      element.ariaPressed = chosen;
      element.disabled = this.#locked;
      if (chosen)
        drawStamp(element.querySelector('svg'), this.#text, size, rotation);
      else
        element.querySelector('svg').replaceChildren();
    });
    this.dispatchEvent(new Event('change'));
  }

  #pressKey(event) {
    if (this.#locked || event.altKey || event.metaKey)
      return;
    const [across, down] = {
      ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1],
    }[event.key] ?? [0, 0];
    if (across || down) {
      const step = event.ctrlKey ? SMALL_STEP : STEP;
      const { x, y, width, height } = this.#rect;
      const { pages } = this.#viewer;
      if (event.shiftKey)
        this.#place(this.#page, {
          x,
          y,
          width: Math.min(width + across * step, pages[this.#page].width - x),
          height: Math.min(height + down * step, pages[this.#page].height - y),
        });
      else
        this.#place(this.#page, { x: x + across * step, y: y + down * step, width, height });
    } else if (event.key === 'PageUp' || event.key === 'PageDown') {
      this.moveToPage(this.#page + (event.key === 'PageUp' ? -1 : 1));
    } else {
      return;
    }
    event.preventDefault();
    this.#box.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  }

  #startDragging(event) {
    if (this.#locked || event.button !== 0)
      return;
    event.preventDefault();
    this.#box.focus({ preventScroll: true });

    const { scroller } = this.#viewer;
    const { corner } = event.target.dataset;
    const box = this.#box.getBoundingClientRect();
    // From the pointer to the corner that follows it.
    const offset = {
      x: (corner?.includes('e') ? box.right : box.left) - event.clientX,
      y: (corner?.includes('s') ? box.bottom : box.top) - event.clientY,
    };
    const before = { page: this.#page, rect: this.#rect };
    let pointer = event;
    const follow = () => {
      const to = { x: pointer.clientX + offset.x, y: pointer.clientY + offset.y };
      if (corner)
        this.#dragCorner(corner, before.rect, to);
      else
        this.#dragBox(to, pointer.clientY);
    };

    const dragging = new AbortController();
    const listen = (target, type, listener) =>
      target.addEventListener(type, listener, { signal: dragging.signal, capture: true });
    const giveUp = () => {
      dragging.abort();
      this.#place(before.page, before.rect);
    };
    // The scroller gets the events of the pointer, wherever it goes, because
    // the box itself changes its parent when it is dragged to another page.
    scroller.setPointerCapture(event.pointerId);
    listen(scroller, 'pointermove', moved => {
      pointer = moved;
      follow();
    });
    listen(scroller, 'pointerup', () => dragging.abort());
    listen(scroller, 'pointercancel', giveUp);
    listen(window, 'keydown', key => {
      if (key.key === 'Escape')
        giveUp();
    });

    const scrollAlong = () => {
      if (dragging.signal.aborted)
        return;
      const view = scroller.getBoundingClientRect();
      const speed = (position, start, end) =>
        (Math.min(0, position - start - SCROLL_ZONE) + Math.max(0, position - end + SCROLL_ZONE)) / 4;
      const { scrollLeft, scrollTop } = scroller;
      scroller.scrollBy(speed(pointer.clientX, view.left, view.right), speed(pointer.clientY, view.top, view.bottom));
      if (scroller.scrollLeft !== scrollLeft || scroller.scrollTop !== scrollTop)
        follow();
      requestAnimationFrame(scrollAlong);
    };
    requestAnimationFrame(scrollAlong);
  }

  /** `to` is where the top left corner should be in the window. */
  #dragBox(to, pointerY) {
    const { pages } = this.#viewer;
    // The first page that does not end above the pointer, or the last one.
    const page = pages.find(({ element }) => pointerY < element.getBoundingClientRect().bottom + 8) ?? pages.at(-1);
    const { width, height } = this.#rect;
    this.#place(page.index, { ...onPage(page, to), width, height });
  }

  /** The opposite corner of `rect` stays where it is. */
  #dragCorner(corner, rect, to) {
    const page = this.#viewer.pages[this.#page];
    const { x, y } = onPage(page, to);
    const west = corner.includes('w');
    const north = corner.includes('n');
    const right = rect.x + rect.width;
    const bottom = rect.y + rect.height;
    const width = clamp(west ? right - x : x - rect.x, LEAST_WIDTH, west ? right : page.width - rect.x);
    const height = clamp(north ? bottom - y : y - rect.y, leastHeight(this.#text, width),
      north ? bottom : page.height - rect.y);
    this.#place(this.#page, { x: west ? right - width : rect.x, y: north ? bottom - height : rect.y, width, height });
  }
}
