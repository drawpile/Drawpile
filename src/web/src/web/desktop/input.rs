// SPDX-License-Identifier: GPL-3.0-or-later
//! Single-line modal editor. Windows reports UTF-16, GPUI shapes UTF-8, and
//! navigation follows grapheme boundaries. Only OK/Enter submits a command.
use super::*;
use gpui::{
    ClipboardItem, ElementInputHandler, EntityInputHandler, Keystroke, ShapedLine, UTF16Selection,
};
use std::ops::Range;
use unicode_segmentation::UnicodeSegmentation;

#[derive(Default, Clone)]
struct Value {
    text: String,
    anchor: usize,
    head: usize,
}

impl Value {
    fn selection(&self) -> Range<usize> {
        self.anchor.min(self.head)..self.anchor.max(self.head)
    }

    fn move_to(&mut self, offset: usize, extend: bool) {
        self.head = offset;
        if !extend {
            self.anchor = offset;
        }
    }

    fn adjacent(&self, forward: bool) -> usize {
        let mut boundaries = self.text.grapheme_indices(true).map(|(i, _)| i);
        if forward {
            boundaries
                .find(|&i| i > self.head)
                .unwrap_or(self.text.len())
        } else {
            boundaries.rfind(|&i| i < self.head).unwrap_or(0)
        }
    }

    fn utf16(&self, range: Range<usize>) -> Range<usize> {
        let offset = |i| self.text[..i].encode_utf16().count();
        offset(range.start)..offset(range.end)
    }
}

fn bytes(text: &str, range: Range<usize>) -> Range<usize> {
    let offset = |mut units: usize| {
        for (i, c) in text.char_indices() {
            if units < c.len_utf16() {
                return i;
            }
            units -= c.len_utf16();
        }
        text.len()
    };
    offset(range.start)..offset(range.end.max(range.start))
}

#[derive(Default)]
pub(super) struct Field {
    value: Value,
    marked: Option<Range<usize>>,
    before_ime: Option<Value>,
    undo: Vec<Value>,
    redo: Vec<Value>,
    layout: Option<(ShapedLine, gpui::Point<Pixels>)>,
}

impl Field {
    pub(super) fn new(text: String) -> Self {
        Self {
            value: Value {
                head: text.len(),
                text,
                anchor: 0,
            },
            ..Default::default()
        }
    }

    pub(super) fn composing(&self) -> bool {
        self.marked.is_some()
    }
    pub(super) fn text(&self) -> &str {
        &self.value.text
    }

    fn record(&mut self, old: Value) {
        if old.text == self.value.text {
            return;
        }
        if self.undo.len() == 32 {
            self.undo.remove(0);
        }
        self.undo.push(old);
        self.redo.clear();
    }

    fn history(&mut self, redo: bool) {
        let (from, to) = if redo {
            (&mut self.redo, &mut self.undo)
        } else {
            (&mut self.undo, &mut self.redo)
        };
        if let Some(other) = from.pop() {
            to.push(std::mem::replace(&mut self.value, other));
            self.layout = None;
        }
    }

    fn replace(
        &mut self,
        range: Option<Range<usize>>,
        input: &str,
        mark: bool,
        caret: Option<Range<usize>>,
    ) {
        let composing = self.composing();
        let range = range
            .map(|r| bytes(self.text(), r))
            .or_else(|| self.marked.take())
            .unwrap_or_else(|| self.value.selection());
        self.marked = None;
        self.layout = None;
        let old = self.before_ime.take().unwrap_or_else(|| self.value.clone());
        // WM_IME_COMPOSITION with zero lParam cancels the preedit.
        if input.is_empty() && (mark || composing) {
            self.value = old;
            return;
        }
        let start = range.start;
        let remaining =
            self.text()[..start].chars().count() + self.text()[range.end..].chars().count();
        let insert: String = input
            .chars()
            .filter(|c| !c.is_control())
            .take(48usize.saturating_sub(remaining))
            .collect();
        if !input.is_empty() && insert.is_empty() {
            self.value = old;
            return;
        }
        self.value.text.replace_range(range, &insert);
        let end = start + insert.len();
        self.value.move_to(end, false);
        if mark {
            self.before_ime = Some(old);
            self.marked = Some(start..end);
            if let Some(r) = caret {
                let r = bytes(&insert, r);
                self.value.anchor = start + r.start;
                self.value.head = start + r.end;
            }
        } else {
            self.record(old);
        }
    }

    fn index(&self, x: Pixels) -> Option<usize> {
        let (line, origin) = self.layout.as_ref()?;
        let hit = line.closest_index_for_x(x - origin.x);
        self.text()
            .grapheme_indices(true)
            .map(|(i, _)| i)
            .chain(std::iter::once(self.text().len()))
            .min_by_key(|&i| i.abs_diff(hit))
    }
}

impl Board {
    fn editing_text(&self) -> bool {
        matches!(self.native.dialog, Some(Dialog::Rename(_) | Dialog::Color))
    }

    fn field_changed(&self, window: &Window, cx: &mut Context<Self>) {
        if let Some(focus) = &self.native.focus {
            window.notify_text_input_changed(focus);
        }
        cx.notify();
    }

    pub(super) fn edit_field(
        &mut self,
        key: &Keystroke,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) -> bool {
        if !self.editing_text() || key.modifiers.alt {
            return false;
        }
        let field = &mut self.native.field;
        let v = &mut field.value;
        let shift = key.modifiers.shift;
        let key_name = key.key.as_str();
        let selection = v.selection();
        match (key.modifiers.control, key_name) {
            (true, "a") => {
                v.anchor = 0;
                v.head = v.text.len();
            }
            (true, "c" | "x") if !selection.is_empty() => {
                cx.write_to_clipboard(ClipboardItem::new_string(v.text[selection].to_owned()));
                if key_name == "x" {
                    field.replace(None, "", false, None);
                }
            }
            (true, "v") => {
                if let Some(text) = cx
                    .read_from_clipboard()
                    .and_then(|item| item.text())
                    .filter(|s| !s.is_empty())
                {
                    field.replace(None, &text, false, None);
                }
            }
            (true, "z" | "y") => field.history(shift || key_name == "y"),
            (_, "home") => v.move_to(0, shift),
            (_, "end") => v.move_to(v.text.len(), shift),
            (false, "left" | "right") => {
                let forward = key_name == "right";
                let next = if !shift && !selection.is_empty() {
                    if forward {
                        selection.end
                    } else {
                        selection.start
                    }
                } else {
                    v.adjacent(forward)
                };
                v.move_to(next, shift);
            }
            (false, "backspace" | "delete") => {
                let delete = selection.is_empty().then(|| {
                    let i = v.adjacent(key_name == "delete");
                    v.utf16(i.min(v.head)..i.max(v.head))
                });
                field.replace(delete, "", false, None);
            }
            // Text arrives via WM_CHAR or the IME. Never also insert key_char.
            _ => return false,
        }
        self.field_changed(window, cx);
        true
    }
}

impl EntityInputHandler for Board {
    fn accepts_text_input(&self, _: &mut Window, _: &mut Context<Self>) -> bool {
        self.editing_text()
    }

    fn text_for_range(
        &mut self,
        range: Range<usize>,
        adjusted: &mut Option<Range<usize>>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<String> {
        if !self.editing_text() {
            return None;
        }
        let v = &self.native.field.value;
        let r = bytes(&v.text, range);
        *adjusted = Some(v.utf16(r.clone()));
        Some(v.text[r].to_owned())
    }

    fn selected_text_range(
        &mut self,
        _: bool,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<UTF16Selection> {
        let v = &self.native.field.value;
        self.editing_text().then(|| UTF16Selection {
            range: v.utf16(v.selection()),
            reversed: v.head < v.anchor,
        })
    }

    fn marked_text_range(&self, _: &mut Window, _: &mut Context<Self>) -> Option<Range<usize>> {
        if !self.editing_text() {
            return None;
        }
        let field = &self.native.field;
        Some(field.value.utf16(field.marked.clone()?))
    }

    fn unmark_text(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let field = &mut self.native.field;
        if let Some(old) = field.before_ime.take() {
            field.marked = None;
            field.record(old);
            self.field_changed(window, cx);
        }
    }

    fn replace_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if self.editing_text() {
            self.native.field.replace(range, text, false, None);
            self.field_changed(window, cx);
        }
    }

    fn replace_and_mark_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        selection: Option<Range<usize>>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if self.editing_text() {
            self.native.field.replace(range, text, true, selection);
            self.field_changed(window, cx);
        }
    }

    fn bounds_for_range(
        &mut self,
        range: Range<usize>,
        bounds: Bounds<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<Bounds<Pixels>> {
        if !self.editing_text() {
            return None;
        }
        let field = &self.native.field;
        let (line, origin) = field.layout.as_ref()?;
        let r = bytes(field.text(), range);
        let x = |index| (origin.x + line.x_for_index(index)).clamp(bounds.left(), bounds.right());
        Some(Bounds::from_corners(
            point(x(r.start), bounds.top()),
            point(x(r.end), bounds.bottom()),
        ))
    }

    fn character_index_for_point(
        &mut self,
        position: gpui::Point<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<usize> {
        if !self.editing_text() {
            return None;
        }
        let field = &self.native.field;
        let i = field.index(position.x)?;
        Some(field.value.utf16(i..i).start)
    }

    fn set_selected_text_range(
        &mut self,
        range: Range<usize>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if self.editing_text() {
            let v = &mut self.native.field.value;
            let r = bytes(&v.text, range);
            v.anchor = r.start;
            v.head = r.end;
            self.field_changed(window, cx);
        }
    }

    fn text_length_utf16(&mut self, _: &mut Window, _: &mut Context<Self>) -> Option<usize> {
        self.editing_text()
            .then(|| self.native.field.text().encode_utf16().count())
    }
}

pub(super) fn render(focus: FocusHandle, cx: &mut Context<Board>) -> impl IntoElement {
    let board = cx.entity();
    div()
        .w(px(304.))
        .p_2()
        .rounded_md()
        .bg(rgb(0x17191e))
        .overflow_hidden()
        .cursor_text()
        .on_mouse_down(
            MouseButton::Left,
            cx.listener(|b, e: &MouseDownEvent, window, cx| {
                let field = &mut b.native.field;
                if !field.composing()
                    && let Some(i) = field.index(e.position.x)
                {
                    field.value.move_to(i, e.modifiers.shift);
                    b.field_changed(window, cx);
                }
            }),
        )
        .child(
            canvas(
                |_, _, _| (),
                move |bounds, (), window, cx| {
                    window.handle_input(
                        &focus,
                        ElementInputHandler::new(bounds, board.clone()),
                        cx,
                    );
                    let field = &board.read(cx).native.field;
                    let v = &field.value;
                    let style = window.text_style();
                    let run = gpui::TextRun {
                        len: v.text.len(),
                        font: style.font(),
                        color: style.color,
                        background_color: None,
                        underline: None,
                        strikethrough: None,
                    };
                    let line = window.text_system().shape_line(
                        v.text.clone().into(),
                        style.font_size.to_pixels(window.rem_size()),
                        &[run],
                        None,
                    );
                    let mut origin = bounds.origin;
                    origin.x -= (line.x_for_index(v.head) + px(2.) - bounds.size.width).max(px(0.));
                    let x = |i| origin.x + line.x_for_index(i);
                    let range = v.selection();
                    if range.is_empty() {
                        window.paint_quad(gpui::fill(
                            Bounds::new(
                                point(x(v.head), origin.y),
                                size(px(1.5), bounds.size.height),
                            ),
                            rgb(0xffffff),
                        ));
                    } else {
                        window.paint_quad(gpui::fill(
                            Bounds::from_corners(
                                point(x(range.start), origin.y),
                                point(x(range.end), bounds.bottom()),
                            ),
                            rgb(0x315c9e),
                        ));
                    }
                    if let Some(r) = &field.marked {
                        window.paint_quad(gpui::fill(
                            Bounds::from_corners(
                                point(x(r.start), bounds.bottom() - px(2.)),
                                point(x(r.end), bounds.bottom()),
                            ),
                            rgb(0x77bcff),
                        ));
                    }
                    let _ = line.paint(
                        origin,
                        bounds.size.height,
                        gpui::TextAlign::Left,
                        None,
                        window,
                        cx,
                    );
                    board.update(cx, |b, _| b.native.field.layout = Some((line, origin)));
                },
            )
            .w_full()
            .h(px(22.)),
        )
}

pub(super) fn smoke_test(b: &mut Board, w: &mut Window, cx: &mut Context<Board>) {
    let id = b.active;
    let old = b.session.drawing.layer(id).unwrap().name.clone();
    assert!(b.native.field.layout.is_some());
    b.replace_and_mark_text_in_range(None, "せん", Some(2..2), w, cx);
    b.replace_and_mark_text_in_range(None, "線画", Some(2..2), w, cx);
    assert_eq!(b.marked_text_range(w, cx), Some(0..2));
    b.accept(cx);
    assert_eq!(b.session.drawing.layer(id).unwrap().name, old);
    b.replace_text_in_range(None, "線画🎨", w, cx);
    assert_eq!(b.selected_text_range(false, w, cx).unwrap().range, 4..4);
    assert!(b.edit_field(&Keystroke::parse("ctrl-z").unwrap(), w, cx));
    assert_eq!(b.native.field.text(), "initial");
    assert!(b.session.can_edit(false));
    assert!(b.edit_field(&Keystroke::parse("ctrl-y").unwrap(), w, cx));
    b.accept(cx);
    assert_eq!(b.session.drawing.layer(id).unwrap().name, "線画🎨");
    assert!(!b.accepts_text_input(w, cx));
    b.replace_text_in_range(None, "late", w, cx);
    assert_eq!(b.native.field.text(), "線画🎨");
    b.choose_color(0, cx);
    b.replace_text_in_range(None, "+12345", w, cx);
    b.accept(cx);
    assert!(b.accepts_text_input(w, cx));
    b.set_selected_text_range(0..6, w, cx);
    b.replace_text_in_range(None, "#356abc", w, cx);
    b.accept(cx);
    assert_eq!(b.brush.color, [0x35, 0x6a, 0xbc]);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ime_replaces_selected_text_and_undo_is_one_step() {
        let mut f = Field::new("🎨青い空".into());
        f.replace(Some(2..4), "あかい", true, Some(2..2));
        assert_eq!(f.text(), "🎨あかい空");
        assert_eq!(f.value.utf16(f.value.selection()), 4..4);
        f.replace(None, "赤い", true, None);
        f.replace(None, "赤い", false, None);
        assert_eq!(f.text(), "🎨赤い空");
        f.history(false);
        assert_eq!(f.text(), "🎨青い空");
        f.history(true);
        assert_eq!(f.text(), "🎨赤い空");
    }

    #[test]
    fn cancelled_preedit_restores_selection() {
        let mut f = Field::new("元".into());
        f.replace(None, "か", true, None);
        f.replace(None, "", false, None);
        assert_eq!(f.text(), "元");
        assert_eq!(f.value.selection(), 0.."元".len());
        assert!(f.undo.is_empty() && !f.composing());
    }

    #[test]
    fn navigation_and_utf16_do_not_split_emoji_or_combining_kana() {
        let mut v = Value {
            text: "👩‍🎨か\u{3099}".into(),
            ..Default::default()
        };
        let split = "👩‍🎨".len();
        assert_eq!(bytes(&v.text, 1..5), 0..split);
        assert_eq!(v.adjacent(true), split);
        v.move_to(v.text.len(), false);
        assert_eq!(v.adjacent(false), split);
        assert_eq!(bytes(&v.text, 42..99), v.text.len()..v.text.len());
    }

    #[test]
    fn single_line_limit_preserves_suffix() {
        let mut f = Field::new("前後".into());
        f.replace(Some(1..1), &"\r\n青".repeat(60), false, None);
        assert_eq!(f.text(), format!("前{}後", "青".repeat(46)));
        assert!(Command::Rename(0, f.text().into()).valid());
    }
}
