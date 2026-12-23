// SPDX-License-Identifier: GPL-3.0-or-later
//
// The page number and the zoom above the document.

import { formatPercent, t } from './texts.js';
import { ZOOM_STEPS } from './viewer.js';

const $ = id => document.getElementById(id);

export function connectToolbar(viewer) {
  const render = () => {
    const { current, pages, zoom, zoomMode } = viewer;
    if (document.activeElement !== $('page'))
      $('page').value = current + 1;
    $('page-count').textContent = t('ofPages', { count: pages.length });
    $('previous-page').disabled = current === 0;
    $('next-page').disabled = current >= pages.length - 1;
    if ($('zoom').length < ZOOM_STEPS.length)
      $('zoom').append(...ZOOM_STEPS.map(step => new Option(formatPercent(step), step)));
    $('zoom').value = zoomMode;
    $('zoom-out').disabled = zoom <= ZOOM_STEPS[0];
    $('zoom-in').disabled = zoom >= ZOOM_STEPS.at(-1);
  };
  viewer.addEventListener('view', render);

  $('previous-page').addEventListener('click', () => viewer.goTo(viewer.current - 1));
  $('next-page').addEventListener('click', () => viewer.goTo(viewer.current + 1));
  $('page').addEventListener('focus', () => $('page').select());
  $('page').addEventListener('change', () => {
    const number = parseInt($('page').value, 10);
    if (!Number.isNaN(number))
      viewer.goTo(number - 1);
    $('page').blur();
  });
  $('page').addEventListener('blur', render);

  $('zoom-out').addEventListener('click', () => viewer.zoomOut());
  $('zoom-in').addEventListener('click', () => viewer.zoomIn());
  $('zoom').addEventListener('change', ({ target }) => {
    viewer.zoomMode = Number(target.value) || target.value;
  });
}
