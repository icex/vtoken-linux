// SPDX-License-Identifier: GPL-3.0-or-later
//
// The pages of the document, one below the other in a scrolling column. A page
// is fetched as an image when it comes near the visible part, and its image is
// dropped when it is far away again, so a document may have any length.

import { t } from './texts.js';

const PIXELS_PER_POINT = 96 / 72;
export const ZOOM_STEPS = [0.25, 0.33, 0.5, 0.67, 0.75, 1, 1.25, 1.5, 2, 3, 4];
/** The automatic zoom fits the width, but does not enlarge beyond this. */
const AUTOMATIC_LIMIT = 1.25;
/** Around the column, as in the style sheet. */
const GAP = 16;
/** The server draws one page at a time; the second request keeps it busy. */
const PARALLEL_REQUESTS = 2;
/** What /api/pages accepts. */
const IMAGE_WIDTH = { least: 50, most: 3000 };

/** Sends "view" when another part of the document is visible, or in another size. */
export class Viewer extends EventTarget {
  #scroller;
  #fetchPage;
  #pages = [];
  #zoom = 'auto';
  #scale = PIXELS_PER_POINT;
  #requests = 0;
  #nearby;

  /** `fetchPage(index, width, signal)` returns the image as a Blob. */
  constructor(scroller, fetchPage) {
    super();
    this.#scroller = scroller;
    this.#fetchPage = fetchPage;
    this.#nearby = new IntersectionObserver(entries => this.#updateNearby(entries),
      { root: scroller, rootMargin: '100% 0px' });
    new ResizeObserver(() => this.#layOut()).observe(scroller);
    scroller.addEventListener('scroll', () => this.#viewChanged());
    this.#watchPixelRatio();
  }

  /** Shows a document from its first page. Takes the pages as the API describes them. */
  open(pages) {
    this.close();
    this.#pages = pages.map(({ width, height, damaged }, index) => {
      const element = document.createElement('div');
      element.className = 'page';
      element.role = 'group';
      element.dataset.index = index;
      element.ariaLabel = t('pageNumber', { page: index + 1 });
      return { index, width, height, damaged, element, near: false, imageWidth: 0, request: null, failed: false };
    });
    for (const page of this.#pages) {
      if (page.damaged)
        this.#showFailure(page);
    }
    this.#scroller.replaceChildren(...this.#pages.map(page => page.element));
    this.#layOut();
    this.#scroller.scrollTo(0, 0);
    for (const { element } of this.#pages)
      this.#nearby.observe(element);
  }

  close() {
    this.#nearby.disconnect();
    for (const page of this.#pages)
      page.request?.abort();
    this.#pages = [];
    this.#scroller.replaceChildren();
  }

  get scroller() {
    return this.#scroller;
  }

  get pages() {
    return this.#pages;
  }

  /** 1 means the real size on paper. */
  get zoom() {
    return this.#scale / PIXELS_PER_POINT;
  }

  /** "auto", "width", "page" or a number. */
  get zoomMode() {
    return this.#zoom;
  }

  set zoomMode(mode) {
    this.#zoom = mode;
    this.#layOut();
  }

  zoomIn() {
    this.zoomMode = ZOOM_STEPS.find(step => step > this.zoom * 1.01) ?? ZOOM_STEPS.at(-1);
  }

  zoomOut() {
    this.zoomMode = ZOOM_STEPS.findLast(step => step < this.zoom * 0.99) ?? ZOOM_STEPS[0];
  }

  /** Index of the page that takes up most of the window. */
  get current() {
    const top = this.#scroller.scrollTop;
    const bottom = top + this.#scroller.clientHeight;
    let best = 0;
    let most = 0;
    for (const { index, element } of this.#pages) {
      const visible = Math.min(bottom, element.offsetTop + element.offsetHeight) - Math.max(top, element.offsetTop);
      if (visible > most + 1)
        [best, most] = [index, visible];
      else if (most > 0 && visible < 0)
        break;
    }
    return best;
  }

  goTo(index) {
    const page = this.#pages[Math.min(Math.max(index, 0), this.#pages.length - 1)];
    this.#scroller.scrollTop = page.element.offsetTop - GAP;
  }

  /** Sets the size of all pages, keeping the middle of the window in place. */
  #layOut() {
    if (!this.#pages.length || !this.#scroller.clientWidth)
      return;
    const { scrollTop, scrollLeft, clientWidth, clientHeight } = this.#scroller;
    const current = this.#pages[this.current];
    const anchor = current.element;
    const middle = {
      x: (scrollLeft + clientWidth / 2 - anchor.offsetLeft) / anchor.offsetWidth,
      y: (scrollTop + clientHeight / 2 - anchor.offsetTop) / anchor.offsetHeight,
    };

    const fitWidth = (clientWidth - 2 * GAP) / Math.max(...this.#pages.map(page => page.width));
    const fitHeight = (clientHeight - 2 * GAP) / current.height;
    this.#scale = {
      auto: Math.min(fitWidth, AUTOMATIC_LIMIT * PIXELS_PER_POINT),
      width: fitWidth,
      page: Math.min(fitWidth, fitHeight),
    }[this.#zoom] ?? this.#zoom * PIXELS_PER_POINT;

    // Whole device pixels, or the browser would blur the images a little.
    const onScreen = points => Math.round(points * this.#scale * devicePixelRatio) / devicePixelRatio;
    for (const { element, width, height } of this.#pages) {
      element.style.width = `${onScreen(width)}px`;
      element.style.height = `${onScreen(height)}px`;
    }

    if (scrollTop > 0)
      this.#scroller.scrollTop = anchor.offsetTop + middle.y * anchor.offsetHeight - clientHeight / 2;
    this.#scroller.scrollLeft = anchor.offsetLeft + middle.x * anchor.offsetWidth - clientWidth / 2;
    this.#viewChanged();
  }

  #viewChanged() {
    this.#loadImages();
    this.dispatchEvent(new Event('view'));
  }

  #updateNearby(entries) {
    for (const { target, isIntersecting } of entries) {
      const page = this.#pages[target.dataset.index];
      if (page?.element !== target)
        continue; // from the document before this one
      page.near = isIntersecting;
      if (!isIntersecting) {
        page.request?.abort();
        page.element.querySelector('img')?.remove();
        page.imageWidth = 0;
      }
    }
    this.#loadImages();
  }

  #imageWidth(page) {
    const width = Math.round(page.width * this.#scale * devicePixelRatio);
    return Math.min(Math.max(width, IMAGE_WIDTH.least), IMAGE_WIDTH.most);
  }

  /** Fetches missing images and those of the wrong size, the closest first. */
  #loadImages() {
    const middle = this.#scroller.scrollTop + this.#scroller.clientHeight / 2;
    const distance = ({ element }) => Math.abs(element.offsetTop + element.offsetHeight / 2 - middle);
    const missing = this.#pages
      .filter(page => page.near && !page.request && !page.failed && page.imageWidth !== this.#imageWidth(page))
      .sort((a, b) => distance(a) - distance(b));
    for (const page of missing.slice(0, PARALLEL_REQUESTS - this.#requests))
      this.#loadImage(page);
  }

  async #loadImage(page) {
    const width = this.#imageWidth(page);
    page.request = new AbortController();
    this.#requests += 1;
    try {
      const image = new Image();
      image.alt = '';
      image.draggable = false;
      const url = URL.createObjectURL(await this.#fetchPage(page.index, width, page.request.signal));
      image.src = url;
      await image.decode().finally(() => URL.revokeObjectURL(url));
      if (page.near) {
        page.element.querySelector('img')?.remove();
        page.element.prepend(image);
        page.imageWidth = width;
      }
    } catch (error) {
      if (error.name !== 'AbortError')
        this.#showFailure(page);
    } finally {
      page.request = null;
      this.#requests -= 1;
      this.#loadImages();
    }
  }

  #showFailure(page) {
    page.failed = true;
    const message = document.createElement('p');
    message.className = 'page-failure';
    message.append(t('pageFailed'));
    page.element.prepend(message);
    if (page.damaged)
      return; // There is nothing else to be had, however often one asks.
    const retry = document.createElement('button');
    retry.type = 'button';
    retry.textContent = t('tryAgain');
    retry.addEventListener('click', () => {
      message.remove();
      page.failed = false;
      this.#loadImages();
    });
    message.append(retry);
  }

  /** The window can move to a screen with another resolution. */
  #watchPixelRatio() {
    matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener('change', () => {
      this.#layOut();
      this.#watchPixelRatio();
    }, { once: true });
  }
}
