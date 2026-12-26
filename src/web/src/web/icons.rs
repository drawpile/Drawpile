// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Board, RAIL, Tool, toolbar_height};
use gpui::{Context, PathBuilder, Render, Window, canvas, div, point, prelude::*, px, rgb};

struct Hint(&'static str);

impl Render for Hint {
    fn render(&mut self, _: &mut Window, _: &mut Context<Self>) -> impl IntoElement {
        div()
            .px_2()
            .py_1()
            .rounded_md()
            .bg(rgb(0x101317))
            .text_sm()
            .text_color(rgb(0xffffff))
            .child(self.0)
    }
}

// The embedded Web font lacks a triangle glyph. Paint the disclosure
// indicator directly so it also renders without system font fallback.
pub(super) fn chevron_down() -> impl IntoElement {
    canvas(
        |_, _, _| (),
        |bounds, _, window, _| {
            let mut path = PathBuilder::stroke(px(1.5));
            let center = bounds.center();
            path.move_to(center + point(px(-4.), px(-2.)));
            path.line_to(center + point(px(0.), px(2.)));
            path.line_to(center + point(px(4.), px(-2.)));
            if let Ok(path) = path.build() {
                window.paint_path(path, rgb(0xc9d0dc));
            }
        },
    )
    .size(px(10.))
    .flex_none()
}

// The rail uses the same 20-unit coordinate system for every stroke icon.
fn icon(tool: Tool, erase: bool, selected: bool) -> impl IntoElement {
    canvas(
        |_, _, _| (),
        move |bounds, _, window, _| {
            let mut path = PathBuilder::stroke(px(1.7));
            let p = |x: f32, y: f32| bounds.origin + point(px(x), px(y));
            let mut line = |points: &[(f32, f32)]| {
                path.move_to(p(points[0].0, points[0].1));
                for &(x, y) in &points[1..] {
                    path.line_to(p(x, y));
                }
            };
            match tool {
                Tool::Draw if erase => {
                    line(&[(2., 12.), (12., 2.), (18., 8.), (8., 18.), (2., 12.)]);
                    line(&[(8., 6.), (14., 12.)]);
                    line(&[(8., 18.), (18., 18.)]);
                }
                Tool::Draw => {
                    line(&[
                        (2., 18.),
                        (4., 12.),
                        (14., 2.),
                        (18., 6.),
                        (8., 16.),
                        (2., 18.),
                    ]);
                    line(&[(4., 12.), (8., 16.)]);
                    line(&[(11., 5.), (15., 9.)]);
                }
                Tool::Pick => {
                    line(&[
                        (2., 18.),
                        (4., 13.),
                        (11., 6.),
                        (14., 9.),
                        (7., 16.),
                        (2., 18.),
                    ]);
                    line(&[(9., 4.), (16., 11.)]);
                    line(&[(11., 6.), (15., 2.), (18., 5.), (14., 9.)]);
                }
                Tool::Fill => {
                    line(&[
                        (2., 10.),
                        (9., 3.),
                        (16., 10.),
                        (9., 17.),
                        (2., 10.),
                        (16., 10.),
                    ]);
                    line(&[(6., 1.), (10., 5.)]);
                    line(&[(17., 13.), (15., 17.), (17., 18.), (19., 17.), (17., 13.)]);
                }
                Tool::Select => {
                    for i in [3., 9., 15.] {
                        for edge in [2., 18.] {
                            line(&[(edge, i - 1.), (edge, i + 2.)]);
                            line(&[(i - 1., edge), (i + 2., edge)]);
                        }
                    }
                }
                Tool::Pan => {
                    line(&[(10., 1.), (10., 19.)]);
                    line(&[(1., 10.), (19., 10.)]);
                    line(&[(6., 5.), (10., 1.), (14., 5.)]);
                    line(&[(6., 15.), (10., 19.), (14., 15.)]);
                    line(&[(5., 6.), (1., 10.), (5., 14.)]);
                    line(&[(15., 6.), (19., 10.), (15., 14.)]);
                }
                Tool::Gradient => {
                    line(&[(2., 3.), (18., 3.), (18., 17.), (2., 17.), (2., 3.)]);
                    for x in [4., 6., 9., 13.] {
                        line(&[(x, 4.), (x, 16.)]);
                    }
                }
                Tool::Line => line(&[(2., 18.), (18., 2.)]),
                Tool::Rectangle => line(&[(2., 4.), (18., 4.), (18., 16.), (2., 16.), (2., 4.)]),
                Tool::Ellipse => {
                    path.move_to(p(2., 10.));
                    path.cubic_bezier_to(p(18., 10.), p(2., 1.), p(18., 1.));
                    path.cubic_bezier_to(p(2., 10.), p(18., 19.), p(2., 19.));
                    path.close();
                }
            }
            if let Ok(path) = path.build() {
                window.paint_path(path, rgb(if selected { 0xffffff } else { 0xc9d0dc }));
            }
        },
    )
    .size(px(20.))
}

impl Board {
    pub fn rail(&self, window: &Window, cx: &mut Context<Self>) -> impl IntoElement {
        let mut rail = div()
            .id("tools")
            .absolute()
            .left(px(0.))
            .top(toolbar_height(window))
            .bottom(px(0.))
            .w(RAIL)
            .bg(rgb(0x24272e))
            .border_r_1()
            .border_color(rgb(0x333840))
            .flex()
            .flex_col()
            .items_center()
            .pt_2()
            .gap_1()
            .overflow_y_scroll();
        for (name, tool, erase) in [
            ("Brush · B", Tool::Draw, false),
            ("Eraser · E", Tool::Draw, true),
            ("Fill · F", Tool::Fill, false),
            ("Pick · I", Tool::Pick, false),
            ("Select · S", Tool::Select, false),
            ("Pan", Tool::Pan, false),
            ("Line · U", Tool::Line, false),
            ("Rectangle · R", Tool::Rectangle, false),
            ("Ellipse · O", Tool::Ellipse, false),
            ("Gradient · G", Tool::Gradient, false),
        ] {
            let selected =
                self.view.tool == tool && (tool != Tool::Draw || self.brush.erase == erase);
            rail = rail.child(
                div()
                    .id(name)
                    .size(px(36.))
                    .flex_none()
                    .rounded_md()
                    .flex()
                    .items_center()
                    .justify_center()
                    .cursor_pointer()
                    .bg(rgb(if selected { 0x315c9e } else { 0x24272e }))
                    .hover(|style| style.bg(rgb(if selected { 0x3769b6 } else { 0x363b45 })))
                    .child(icon(tool, erase, selected))
                    .tooltip(move |_, cx| cx.new(|_| Hint(name)).into())
                    .on_click(cx.listener(move |board, _, _, cx| {
                        board.brush.erase = erase;
                        board.set_tool(tool, cx);
                    })),
            );
        }
        rail
    }
}
