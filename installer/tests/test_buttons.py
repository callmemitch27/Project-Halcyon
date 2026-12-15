import unittest

import app

try:
    import tkinter as tk
    ROOT = tk.Tk()
except Exception:   # no display (e.g. a headless CI runner)
    ROOT = None


@unittest.skipIf(ROOT is None, 'needs a display')
class ClickOnRelease(unittest.TestCase):
    def setUp(self):
        self.frame = tk.Frame(ROOT, width=200, height=100)
        self.frame.pack()
        self.addCleanup(self.frame.destroy)

    def widget(self, clicks):
        w = tk.Label(self.frame, text='button', width=20, height=3)
        w.place(x=0, y=0)
        app.on_click(w, lambda e: clicks.append(w))
        ROOT.update()
        return w

    def test_press_and_release_inside_fires_once(self):
        clicks = []
        w = self.widget(clicks)
        w.event_generate('<ButtonPress-1>', x=5, y=5)
        self.assertEqual(clicks, [])   # nothing happens on the press
        w.event_generate('<ButtonRelease-1>', x=5, y=5)
        self.assertEqual(clicks, [w])

    def test_release_on_a_widget_drawn_after_the_press_does_nothing(self):
        # The DONE screen's button replaced the screen on its press, and the rest of the click picked
        # the cart mode drawn in the same spot.
        clicks = []
        first = self.widget(clicks)
        first.event_generate('<ButtonPress-1>', x=5, y=5)
        first.destroy()
        second = self.widget(clicks)
        second.event_generate('<ButtonRelease-1>', x=5, y=5)
        self.assertEqual(clicks, [])

    def test_dragging_off_before_release_cancels(self):
        clicks = []
        w = self.widget(clicks)
        w.event_generate('<ButtonPress-1>', x=5, y=5)
        w.event_generate('<ButtonRelease-1>', x=w.winfo_width() + 10, y=5)
        self.assertEqual(clicks, [])

    def test_pixel_button_runs_its_command_on_release(self):
        ran = []
        b = app.PixelButton(self.frame, 'OK', lambda: ran.append(1), ('Helvetica', 12))
        b.place(x=0, y=0)
        ROOT.update()
        b.event_generate('<ButtonPress-1>', x=3, y=3)
        self.assertEqual(ran, [])
        b.event_generate('<ButtonRelease-1>', x=3, y=3)
        self.assertEqual(ran, [1])


@unittest.skipIf(ROOT is None, 'needs a display')
class FlatWidgets(unittest.TestCase):
    FONT = ('Helvetica', 11)

    def setUp(self):
        self.frame = tk.Frame(ROOT)
        self.frame.pack()
        self.addCleanup(self.frame.destroy)

    def click(self, widget, x, y):
        widget.event_generate('<ButtonPress-1>', x=x, y=y)
        widget.event_generate('<ButtonRelease-1>', x=x, y=y)

    def test_buttons_are_flat(self):
        b = app.PixelButton(self.frame, 'OK', lambda: None, self.FONT)
        self.assertFalse(hasattr(app.T, 'lip'))
        self.assertEqual(b.RADIUS, 8)
        self.assertEqual(b.h, b.font.metrics('linespace') + 16)
        b.draw()
        # No lip: one rounded face of radius 8 and the label, nothing drawn under or below the face.
        face, label = b.find_all()
        self.assertEqual(b.type(face), 'polygon')
        self.assertEqual(b.coords(face), [float(c) for c in app.rounded_points(0, 0, b.w, b.h, 8)])
        self.assertEqual(b.type(label), 'text')

    def test_segmented_and_tabs(self):
        got = []
        seg = app.Segmented(self.frame, [('a', 'One'), ('b', 'Two'), ('c', 'Three')], 'a', got.append, font=self.FONT)
        seg.pack()
        ROOT.update()
        self.assertEqual(seg.value, 'a')
        self.click(seg, seg.winfo_width() // 2, 5)   # the middle option
        self.assertEqual(got, ['b'])
        self.assertEqual(seg.value, 'b')
        self.assertTrue(seg.find_withtag('selected'))
        # The picked option's label sits on top of its pill, not hidden under it.
        items = seg.find_all()
        label = next(i for i in items if seg.type(i) == 'text' and seg.itemcget(i, 'text') == 'Two')
        self.assertGreater(items.index(label), items.index(seg.find_withtag('selected')[0]))
        tabs_got = []
        tabs = app.Tabs(self.frame, ['Update', 'Library'], 'Update', tabs_got.append, font=self.FONT)
        tabs.pack()
        ROOT.update()
        self.click(tabs, tabs.winfo_width() - 5, 5)
        self.assertEqual(tabs_got, ['Library'])
        self.assertEqual(tabs.current, 'Library')
        tabs.set_enabled(False)
        self.click(tabs, 5, 5)
        self.assertEqual(tabs_got, ['Library'])
        self.assertEqual(tabs.current, 'Library')

    def test_tick_row_and_progress(self):
        from plan import Row
        fake = type('A', (), {'f_body': self.FONT, 'f_small': self.FONT, 'f_mono': self.FONT})()
        ticked = []
        row = Row('mcu', 'Main firmware', 'v1.2 to v1.3', True, False, '', 'Check the cable')
        w = app.TickRow(fake, self.frame, row, ticked.append)
        w.configure(width=300)
        w.pack(fill='x')
        ROOT.update()
        self.assertTrue(w.ticked)
        self.click(w, 5, 5)
        self.assertEqual(ticked, ['mcu'])
        w.set_progress(0.5, 'Writing 50%')
        self.assertTrue(w.find_withtag('bar'))
        w.set_progress(None, '')
        self.assertFalse(w.find_withtag('bar'))
        lock = app.TickRow(fake, self.frame, Row('fpga', 'Core', 'same', True, True), ticked.append)
        lock.configure(width=300)
        lock.pack()
        ROOT.update()
        self.click(lock, 5, 5)
        self.assertEqual(ticked, ['mcu'])   # a locked row ignores clicks


if __name__ == '__main__':
    unittest.main()
