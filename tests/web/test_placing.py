# SPDX-License-Identifier: GPL-3.0-or-later
"""Choosing the place of the signature."""

import unittest

import samples
from pagetest import PageTest

# Where the box is on the screen: the page, then position and size in fractions of it.
PLACE = """(() => {
  const box = document.querySelector('#signature');
  const page = box.parentNode.getBoundingClientRect();
  const { x, y, width, height } = box.getBoundingClientRect();
  return [Number(box.parentNode.dataset.index), (x - page.x) / page.width, (y - page.y) / page.height,
    width / page.width, height / page.height];
})()"""
A4 = samples.A4


def corner(box, name):
    x, y, width, height = box
    return x + (width if "e" in name else 0), y + (height if "s" in name else 0)


class Placing(PageTest):
    async def asyncSetUp(self):
        await super().asyncSetUp()
        self.fake.about["form.pdf"] = {"fields": [
            {"name": "Prestator", "page": 2, "rect": {"x": 0.12, "y": 0.8, "width": 0.3, "height": 0.07}},
            {"name": "Beneficiar", "page": 2, "rect": {"x": 0.6, "y": 0.8, "width": 0.3, "height": 0.07}}]}

    async def show(self):
        """Scrolls to the signature. The button for that is only there when it is needed."""
        if await self.page.text("#show-place"):
            await self.page.click("#show-place")
            await self.page.until("!document.querySelector('#show-place').checkVisibility()")

    async def open_at_the_signature(self, name="contract.pdf", data=None):
        await self.open(name, data)
        await self.show()

    async def zoom_out(self, times):
        for _ in range(times):
            await self.page.click("#zoom-out")
        await self.show()

    async def focus(self):
        await self.page.run("document.querySelector('#signature').focus()")

    async def assert_place(self, page, *rect, delta=0.002):
        place = await self.page.run(PLACE)
        self.assertEqual(place[0], page)
        for real, wanted in zip(place[1:], rect, strict=True):
            self.assertAlmostEqual(real, wanted, delta=delta, msg=f"{place} instead of {rect}")

    async def points(self):
        """Position and size of the box in points."""
        _, x, y, width, height = await self.page.run(PLACE)
        return x * A4[0], y * A4[1], width * A4[0], height * A4[1]

    async def assert_signed_there(self):
        """What is asked of the server is what the user saw."""
        page, *place = await self.page.run(PLACE)
        appearance = (await self.sign())["appearance"]
        self.assertEqual(appearance["page"], page)
        for real, wanted in zip((appearance["rect"][key] for key in ("x", "y", "width", "height")), place):
            self.assertAlmostEqual(real, wanted, delta=0.0015)

    async def test_preset(self):
        await self.open("contract.pdf")
        self.assertEqual(await self.page.text("#place-page"), "Page 3 of 3")
        await self.show()
        width, height = A4
        await self.assert_place(2, (width - 180 - 28) / width, (height - 44 - 28) / height, 180 / width, 44 / height)
        await self.assert_signed_there()

    async def test_text_in_the_box_fits(self):
        await self.open_at_the_signature()
        # Every line of the preview is inside of the box, whatever it says and however small the box is.
        inside = """(() => {
          const box = document.querySelector('#signature').getBoundingClientRect();
          return [...document.querySelectorAll('#signature text')].map(line => line.getBoundingClientRect())
            .every(line => line.left >= box.left && line.right <= box.right && line.bottom <= box.bottom + 1);
        })()"""
        await self.page.run("document.querySelector('#options').open = true")
        for reason in ("", "Sunt de acord cu toate condițiile " * 5):
            await self.page.type("#reason", reason)
            for size in ((0, 0), (-400, -400), (90, 5)):
                x, y = corner(await self.page.box("#signature"), "se")
                await self.page.drag((x, y), (x + size[0], y + size[1]))
                self.assertTrue(await self.page.run(inside), (reason, size))
        appearance = (await self.sign())["appearance"]
        # The box now shows what was signed; before, it may have been another minute.
        size = float(await self.page.run("document.querySelector('#signature text').getAttribute('font-size')")) / 10
        lines = await self.page.run("[...document.querySelectorAll('#signature text')].map(line => line.textContent)")
        self.assertEqual(lines[:2], ["Digitally signed by", "Ștefan Țăranu-Test"])
        self.assertGreater(len(lines), 5)
        self.assertEqual(appearance["text"].split("\n"), lines)
        self.assertEqual(appearance["fontSize"], size)

    async def test_drag(self):
        await self.open_at_the_signature()
        x, y, width, height = await self.page.box("#signature")
        await self.page.drag((x + 20, y + 10), (x + 20 - 300, y + 10 - 250))
        moved = await self.page.box("#signature")
        for real, wanted in zip(moved, (x - 300, y - 250, width, height)):
            self.assertAlmostEqual(real, wanted, delta=0.6)
        await self.assert_signed_there()

    async def test_drag_with_a_finger(self):
        await self.open_at_the_signature()
        x, y, width, height = await self.page.box("#signature")
        for kind, *points in (("touchStart", (0, 0)), ("touchMove", (-60, -40)), ("touchMove", (-120, -90)), ("touchEnd",)):
            await self.page.call("Input.dispatchTouchEvent", type=kind,
                                 touchPoints=[{"x": x + 20 + dx, "y": y + 10 + dy} for dx, dy in points])
        for real, wanted in zip(await self.page.box("#signature"), (x - 120, y - 90, width, height)):
            self.assertAlmostEqual(real, wanted, delta=0.6)

    async def test_drag_never_leaves_the_page(self):
        await self.open_at_the_signature()
        await self.zoom_out(6)  # Now there is free space around the page.
        for to_x, to_y, x, y in ((1200, 850, 1, 1), (2, 850, 0, 1)):
            start = await self.page.center("#signature")
            await self.page.drag(start, (to_x, to_y))
            place = await self.page.run(PLACE)
            self.assertAlmostEqual(place[1], x * (1 - place[3]), delta=0.001)
            self.assertAlmostEqual(place[2], y * (1 - place[4]), delta=0.001)
        await self.assert_signed_there()

    async def test_drag_to_another_page(self):
        await self.open_at_the_signature()
        await self.zoom_out(5)
        x, y, width, height = await self.page.box(".page:nth-child(2)")
        await self.page.drag(await self.page.center("#signature"), (x + width / 2, y + height / 2))
        _, _, _, wide, high = await self.page.run(PLACE)
        await self.assert_place(1, 0.5 - wide / 2, 0.5 - high / 2, wide, high, delta=0.004)
        self.assertEqual(await self.page.text("#place-page"), "Page 2 of 3")
        await self.assert_signed_there()

    async def test_dragging_to_the_edge_of_the_window_scrolls(self):
        await self.open_at_the_signature()
        _, top, _, _ = await self.page.box("#pages")
        x, y = await self.page.center("#signature")
        await self.page.drag((x, y), (x, top + 10), release=False)
        await self.page.until(f"(([page, , y]) => page === 0 && y < 0.7)({PLACE})")
        await self.page.mouse("mouseReleased", x, top + 10, buttons=0, clickCount=1)
        # It came along and is still under the pointer.
        self.assertAlmostEqual((await self.page.center("#signature"))[1], top + 10, delta=1)

    async def test_escape_gives_up_dragging(self):
        await self.open_at_the_signature()
        before = await self.page.run(PLACE)
        x, y = await self.page.center("#signature")
        await self.page.drag((x, y), (x - 200, y - 200), release=False)
        self.assertNotEqual(await self.page.run(PLACE), before)
        await self.page.press("Escape")
        self.assertEqual(await self.page.run(PLACE), before)
        await self.page.mouse("mouseMoved", x - 100, y - 100)
        await self.page.mouse("mouseReleased", x - 100, y - 100, buttons=0, clickCount=1)
        self.assertEqual(await self.page.run(PLACE), before)

    async def test_resize(self):
        await self.open_at_the_signature()
        for name, fixed in (("nw", "se"), ("ne", "sw"), ("sw", "ne"), ("se", "nw")):
            west, north = "w" in name, "n" in name
            # Larger, smaller, much too small and much too large.
            for dx, dy in ((40, 30), (-55, -20), (-900, -900), (900, 900)):
                with self.subTest(corner=name, dx=dx, dy=dy):
                    # A box of the usual size in the middle of a page at 100 %, or 96 pixels for 72 points.
                    self.fake.load("contract.pdf", samples.contract())
                    self.fake.prefs = {"box": {"width": 180, "height": 44, "left": 200, "top": 400}}
                    await self.page.run("sessionStorage.removeItem('draft')")
                    await self.page.reload()
                    await self.page.appears("#workspace")
                    await self.zoom_out(1)
                    before = await self.points()
                    x, y = await self.page.center(f"[data-corner={name}]")
                    await self.page.drag((x, y), (x - dx if west else x + dx, y - dy if north else y + dy))
                    after = await self.points()
                    for real, wanted in zip(corner(after, fixed), corner(before, fixed)):
                        self.assertAlmostEqual(real, wanted, delta=0.5)
                    left, top, width, height = after
                    if abs(dx) < 100:
                        self.assertAlmostEqual(width - before[2], dx * 0.75, delta=0.5)
                        self.assertAlmostEqual(height - before[3], dy * 0.75, delta=0.5)
                    elif dx < 0:
                        self.assertAlmostEqual(width, 60, delta=0.5)
                        self.assertLess(height, 40)
                    else:
                        self.assertAlmostEqual(0 if west else A4[0], corner(after, name)[0], delta=0.5)
                        self.assertAlmostEqual(0 if north else A4[1], corner(after, name)[1], delta=0.5)
        await self.assert_signed_there()

    async def test_keyboard(self):
        await self.open_at_the_signature()
        width, height = A4
        left, top = width - 28 - 180, height - 28 - 44
        await self.page.run("document.querySelector('#pages').focus()")
        await self.page.press("Tab")
        self.assertEqual(await self.page.run("document.activeElement.id"), "signature")
        self.assertIn("Arrow keys move the box", await self.page.text("#keyboard-help"))
        for keys, x, y, w, h in (
                ([("ArrowLeft",)] * 3, left - 18, top, 180, 44),
                ([("ArrowUp",), ("ArrowUp", "Control")], left - 18, top - 7, 180, 44),
                ([("ArrowRight", "Shift"), ("ArrowDown", "Shift", "Control")], left - 18, top - 7, 186, 45),
                ([("ArrowRight",)] * 9, width - 186, top - 7, 186, 45),
                ([("ArrowRight", "Shift"), ("ArrowLeft", "Shift")], width - 186, top - 7, 180, 45),
                ([("ArrowDown",)] * 9, width - 186, height - 45, 180, 45)):
            with self.subTest(keys=keys):
                for key in keys:
                    await self.page.press(*key)
                await self.assert_place(2, x / width, y / height, w / width, h / height)
        for key, page in (("PageUp", 1), ("PageUp", 0), ("PageUp", 0), ("PageDown", 1)):
            await self.page.press(key)
            self.assertEqual((await self.page.run(PLACE))[0], page)
            self.assertEqual(await self.page.run("document.activeElement.id"), "signature")
            _, top, _, _ = await self.page.box("#pages")
            self.assertGreater((await self.page.box("#signature [data-corner=nw]"))[1], top)
        await self.assert_signed_there()

    async def test_move_to_the_page_on_display(self):
        await self.open("contract.pdf")
        self.assertEqual(await self.page.text("#move-here"), "Move to page 1")
        await self.page.click("#move-here")
        width, height = A4
        await self.assert_place(0, 1 - 208 / width, 1 - 72 / height, 180 / width, 44 / height)
        self.assertEqual(await self.page.text("#move-here"), "")

    async def test_damaged_pages(self):
        self.requests_may_fail = True
        self.fake.about["contract.pdf"] = {"damagedPages": [0, 2]}
        await self.open("contract.pdf")
        # Nothing to click there: asking again would not help.
        self.assertEqual(await self.page.text(".page:nth-child(1)"), "This page could not be displayed.")
        await self.show()
        width, height = A4
        await self.assert_place(1, 1 - 208 / width, 1 - 72 / height, 180 / width, 44 / height)
        await self.focus()
        await self.page.press("PageDown")
        await self.page.click("#next-step")
        await self.page.until_text("#notice", "Page 3 is damaged, so the signature cannot be placed there.")
        await self.focus()
        await self.page.press("PageUp")
        await self.assert_signed_there()

    async def test_rotated_pages(self):
        await self.open_at_the_signature("rotated.pdf", samples.rotated())
        await self.page.resize(1280, 1300)
        await self.zoom_out(6)  # Now all pages are visible and nothing scrolls.
        for page in (3, 2, 1, 0):
            with self.subTest(page=page):
                await self.show()
                x, y, width, height = await self.page.box(f".page:nth-child({page + 1})")
                _, _, wide, high = await self.page.box("#signature")
                await self.page.drag(await self.page.center("#signature"),
                                     (x + width * 0.1 + wide / 2, y + height * 0.2 + high / 2))
                await self.assert_place(page, 0.1, 0.2, wide / width, high / height, delta=0.004)
                await self.assert_signed_there()
                await self.page.drop_files(self.file("rotated.pdf", samples.rotated()))
                await self.page.appears("#review")
                await self.focus()
                for _ in range(4 - page):
                    await self.page.press("PageUp")

    async def test_field(self):
        await self.open_at_the_signature("form.pdf")
        await self.page.click(".field:nth-of-type(2)")
        self.assertEqual(await self.page.text("#signature"), "")
        self.assertTrue(await self.page.run("document.querySelector('[name=kind][value=field]').checked"))
        request = await self.sign()
        self.assertEqual(request["field"], "Beneficiar")
        self.assertEqual(request["appearance"]["page"], 2)
        self.assertEqual(request["appearance"]["rect"], {"x": 0.6, "y": 0.8, "width": 0.3, "height": 0.07})
        self.assertIn("Ștefan Țăranu-Test", request["appearance"]["text"])
        self.assertEqual(request["appearance"]["fontSize"], 14)

    async def test_fields_with_turned_text(self):
        """Documents that are signed already have them. The preview shows it, and the lines are broken to fit."""
        # Where the first line is, and where the other ones follow.
        edges = {90: ("right", "left"), 180: ("bottom", "top"), 270: ("left", "right")}
        places = {90: (0.1, 0.5, 0.08, 0.2), 180: (0.5, 0.1, 0.3, 0.07), 270: (0.7, 0.5, 0.08, 0.2)}
        self.fake.about["signed.pdf"] = {"fields": [
            {"name": f"Turned by {angle}", "page": 2, "rotation": angle,
             "rect": dict(zip(("x", "y", "width", "height"), place))} for angle, place in places.items()]}
        await self.open_at_the_signature("signed.pdf")
        for index, (angle, (first, last)) in enumerate(edges.items(), 1):
            with self.subTest(angle):
                await self.page.click(f".field:nth-of-type({index})")
                box, *lines = await self.page.run(
                    f"[...document.querySelectorAll('.field:nth-of-type({index}), .field:nth-of-type({index}) text')]"
                    ".map(element => element.getBoundingClientRect().toJSON())")
                self.assertGreaterEqual(len(lines), 3)
                for line in lines:
                    self.assertEqual(line["height"] > line["width"], angle != 180)
                    for edge, sign in (("left", 1), ("top", 1), ("right", -1), ("bottom", -1)):
                        self.assertGreaterEqual(sign * (line[edge] - box[edge]), -1, (edge, line, box))
                distances = [abs(line[first] - box[first]) for line in lines]
                self.assertEqual(distances, sorted(distances))
                self.assertLess(distances[0], abs(lines[0][last] - box[last]))
        appearance = (await self.sign())["appearance"]
        self.assertEqual(len(appearance["text"].split("\n")), len(lines))

    async def test_field_from_the_list(self):
        await self.open("form.pdf")
        await self.page.click("[name=kind][value=field]")
        await self.page.run("(field => { field.value = 1; field.dispatchEvent(new Event('change')); })"
                            "(document.querySelector('#field'))")
        self.assertEqual((await self.sign())["field"], "Beneficiar")

    async def test_field_that_cannot_be_seen(self):
        self.fake.about["hidden.pdf"] = {"fields": [
            {"name": "Ascuns", "page": 1, "rect": {"x": 0.5, "y": 0.5, "width": 0, "height": 0}}]}
        await self.open("hidden.pdf")
        await self.page.click("[name=kind][value=field]")
        await self.show()
        self.assertEqual(await self.page.text("#place-page"), "Page 2 of 3")
        self.assertEqual((await self.sign())["field"], "Ascuns")

    async def test_invisible(self):
        await self.open("contract.pdf")
        await self.page.click("[name=kind][value=none]")
        request = await self.sign()
        self.assertIsNone(request["field"])
        self.assertIsNone(request["appearance"])

    async def test_choices_survive_a_reload(self):
        await self.open_at_the_signature()
        await self.page.drag(await self.page.center("#signature"), (400, 300))
        await self.page.click("#options summary")
        await self.page.type("#reason", "Aprobat")
        before = await self.page.run(PLACE)
        await self.page.reload()
        await self.page.appears("#workspace")
        self.assertEqual(await self.page.run(PLACE), before)
        self.assertEqual(await self.page.run("document.querySelector('#reason').value"), "Aprobat")

    async def test_place_is_remembered_for_other_documents(self):
        await self.open_at_the_signature()
        await self.focus()
        await self.page.press("ArrowUp")
        await self.page.press("ArrowRight", "Shift")
        await self.sign()
        self.assertEqual(self.fake.prefs["box"], {"width": 186, "height": 44, "right": 22, "bottom": 34})
        # Wide pages, and there are more of them.
        await self.page.drop_files(self.file("wide.pdf", samples.pdf([(1190.6, 841.9, 0, [])] * 5)))
        await self.page.until_text("#page-count", "of 5")
        await self.assert_place(4, 1 - 208 / 1190.6, 1 - 78 / 841.9, 186 / 1190.6, 44 / 841.9)

    async def test_tiny_page(self):
        await self.open_at_the_signature("label.pdf", samples.pdf([(50, 20, 0, [])]))
        await self.assert_place(0, 0, 0, 1, 1)
        await self.assert_signed_there()

    async def test_strange_preferences_do_no_harm(self):
        self.fake.prefs = {"kind": "field", "field": 7, "page": "1", "box": {"width": "wide", "left": None},
                           "certificate": [], "reason": {"a": 1}, "location": None, "format": "x"}
        await self.open_at_the_signature()
        width, height = A4
        await self.assert_place(2, 1 - 208 / width, 1 - 72 / height, 180 / width, 44 / height)
        request = await self.sign()
        self.assertEqual([request["reason"], request["location"], request["format"]], ["", "", "pkcs7"])


if __name__ == "__main__":
    unittest.main()
