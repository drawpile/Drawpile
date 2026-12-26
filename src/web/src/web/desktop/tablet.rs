// SPDX-License-Identifier: GPL-3.0-or-later
//! Windows Ink for the native GPUI canvas. GPUI still handles the mouse,
//! touchpad, controls and any contact starting outside the freehand tool.
use super::{
    Board, Bounds, Cell, Context, MouseButton, Pixels, PointerEvent, Rc, Window, point, px,
};
use raw_window_handle::{HasWindowHandle, RawWindowHandle};
use smallvec::{SmallVec, smallvec};
use std::{cell::RefCell, collections::BTreeMap, rc::Weak};
use tokio::sync::mpsc::{Sender, channel};
use windows_sys::Win32::{
    Foundation::{HWND, LPARAM, LRESULT, POINT, WPARAM},
    Graphics::Gdi::ScreenToClient,
    UI::{
        Input::Pointer::{
            GetPointerPenInfo, GetPointerPenInfoHistory, POINTER_FLAG_CANCELED,
            POINTER_FLAG_INCONTACT, POINTER_PEN_INFO,
        },
        Shell::{DefSubclassProc, RemoveWindowSubclass, SetWindowSubclass},
        WindowsAndMessaging::{
            PEN_FLAG_ERASER, PEN_FLAG_INVERTED, PEN_MASK_PRESSURE, PT_PEN, WM_CANCELMODE,
            WM_KILLFOCUS, WM_NCDESTROY, WM_POINTERCAPTURECHANGED, WM_POINTERDOWN, WM_POINTERUP,
            WM_POINTERUPDATE,
        },
    },
};

#[derive(Clone, Copy)]
pub(super) struct Pen {
    pub id: u16,
    pub pressure: f32,
    pub erase: bool,
    pub millis: u32,
}

#[derive(Clone, Copy)]
struct Contact {
    id: u16,
    start: u32,
}

// Single events and short coalesced runs fit inside a channel slot.
type Packet = SmallVec<[PointerEvent; 4]>;

pub(super) struct Tablet {
    canvas: Cell<Option<Bounds<Pixels>>>,
    scale: Cell<f32>,
    active: Cell<Option<Contact>>,
    pending: Cell<Option<PointerEvent>>,
    sender: Sender<Packet>,
}

impl Tablet {
    fn new(sender: Sender<Packet>) -> Self {
        Self {
            canvas: Cell::new(None),
            scale: Cell::new(1.),
            active: Cell::new(None),
            pending: Cell::new(None),
            sender,
        }
    }

    pub(super) fn viewport(&self, canvas: Option<Bounds<Pixels>>, scale: f32) {
        self.canvas.set(canvas);
        self.scale.set(scale);
    }

    fn event(
        &self,
        contact: Contact,
        info: &POINTER_PEN_INFO,
        origin: POINT,
        kind: &'static str,
    ) -> PointerEvent {
        let pos = info.pointerInfo.ptPixelLocation;
        let scale = self.scale.get();
        let position = point(
            px((pos.x as f32 + origin.x as f32) / scale),
            px((pos.y as f32 + origin.y as f32) / scale),
        );
        PointerEvent {
            kind,
            position,
            button: Some(MouseButton::Left),
            shift: false,
            pen: Some(Pen {
                id: contact.id,
                pressure: if info.penMask & PEN_MASK_PRESSURE != 0 {
                    info.pressure.min(1024) as f32 / 1024.
                } else {
                    1.
                },
                erase: info.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED) != 0,
                millis: info.pointerInfo.dwTime.wrapping_sub(contact.start),
            }),
        }
    }

    fn begin(&self, info: &POINTER_PEN_INFO, origin: POINT) -> bool {
        let p = info.pointerInfo;
        if self.active.get().is_some()
            || self.sender.capacity() < 2
            || p.pointerType != PT_PEN
            || p.pointerFlags & POINTER_FLAG_CANCELED != 0
            || p.pointerFlags & POINTER_FLAG_INCONTACT == 0
        {
            return false;
        }
        let contact = Contact {
            id: p.pointerId as u16,
            start: p.dwTime,
        };
        let event = self.event(contact, info, origin, "pointerdown");
        if !self
            .canvas
            .get()
            .is_some_and(|b| b.contains(&event.position))
            || self.sender.try_send(smallvec![event]).is_err()
        {
            return false;
        }
        self.active.set(Some(contact));
        true
    }

    fn moves(&self, contact: Contact, newest_first: &[POINTER_PEN_INFO], origin: POINT) {
        let mut samples = newest_first
            .iter()
            .filter(|info| {
                let p = info.pointerInfo;
                p.pointerId == u32::from(contact.id)
                    && p.pointerFlags & (POINTER_FLAG_INCONTACT | POINTER_FLAG_CANCELED)
                        == POINTER_FLAG_INCONTACT
            })
            .map(|info| self.event(contact, info, origin, "pointermove"));
        // There is one producer. Reserve one slot for release/cancellation.
        // While the renderer is stalled keep only the latest contact so
        // the line still reaches its endpoint without blocking Win32.
        if self.sender.capacity() < 2 {
            if let Some(latest) = samples.next() {
                self.pending.set(Some(latest));
            }
            return;
        }
        let mut packet = Packet::new();
        packet.extend(self.pending.take());
        packet.extend(samples.rev());
        if !packet.is_empty() {
            let _ = self.sender.try_send(packet);
        }
    }

    fn finish(&self, released: bool) {
        if let Some(contact) = self.active.take() {
            // The shared stroke engine finishes at the last contact point,
            // never at the pressure-zero release or a capture-loss position.
            let kind = if released {
                "pointerup"
            } else {
                "pointercancel"
            };
            let event = self.event(contact, &Default::default(), POINT::default(), kind);
            let mut packet = Packet::new();
            packet.extend(self.pending.take());
            packet.push(event);
            let _ = self.sender.try_send(packet);
        }
    }

    fn message(&self, window: HWND, msg: u32, id: u16) -> bool {
        if matches!(msg, WM_CANCELMODE | WM_KILLFOCUS) {
            self.finish(false);
            return false;
        }
        let active = self.active.get().filter(|c| c.id == id);
        if msg != WM_POINTERDOWN && active.is_none() {
            return false;
        }
        if msg == WM_POINTERCAPTURECHANGED {
            self.finish(false);
            return false;
        }
        let mut info = POINTER_PEN_INFO::default();
        let mut origin = POINT::default();
        // SAFETY: called on the owning thread during a WM_POINTER message.
        // Both output pointers refer to initialized, writable local storage.
        let valid = unsafe {
            GetPointerPenInfo(id.into(), &mut info) != 0 && ScreenToClient(window, &mut origin) != 0
        };
        if !valid || info.pointerInfo.pointerFlags & POINTER_FLAG_CANCELED != 0 {
            if active.is_some() {
                self.finish(false);
                return true;
            }
            return false;
        }
        if msg == WM_POINTERDOWN {
            return self.begin(&info, origin);
        }
        if let Some(contact) = active {
            if msg == WM_POINTERUP {
                self.finish(true);
            } else if info.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT == 0 {
                self.finish(false);
            } else {
                let count = info.pointerInfo.historyCount;
                if count > 1 {
                    let mut history = [POINTER_PEN_INFO::default(); 64];
                    let mut n = count.min(history.len() as u32);
                    // SAFETY: n is the capacity of the supplied writable prefix.
                    // Some drivers return the total available count instead.
                    let ok = unsafe {
                        GetPointerPenInfoHistory(id.into(), &mut n, history.as_mut_ptr())
                    };
                    if ok != 0 && n > 0 && n as usize <= history.len() {
                        self.moves(contact, &history[..n as usize], origin);
                        return true;
                    }
                }
                self.moves(contact, std::slice::from_ref(&info), origin);
            }
        }
        true
    }
}

// Keep Rust ownership on the UI thread. No object address or GPUI context
// is passed through the Win32 subclass reference value.
thread_local! {
    static WINDOWS: RefCell<BTreeMap<usize, Weak<Tablet>>> = RefCell::new(BTreeMap::new());
}

unsafe extern "system" fn dispatch(
    window: HWND,
    msg: u32,
    w: WPARAM,
    l: LPARAM,
    key: usize,
    _: usize,
) -> LRESULT {
    if msg == WM_NCDESTROY {
        WINDOWS.with_borrow_mut(|map| map.remove(&key));
        // SAFETY: remove exactly this callback from its own live window.
        unsafe { RemoveWindowSubclass(window, Some(dispatch), key) };
    } else if matches!(
        msg,
        WM_POINTERDOWN
            | WM_POINTERUPDATE
            | WM_POINTERUP
            | WM_POINTERCAPTURECHANGED
            | WM_KILLFOCUS
            | WM_CANCELMODE
    ) && let Some(tablet) =
        WINDOWS.with_borrow(|map| map.get(&key).and_then(Weak::upgrade))
        && tablet.message(window, msg, w as u16)
    {
        // Do not promote handled pen input to synthetic mouse events.
        return 0;
    }
    // SAFETY: forward the untouched arguments of the current message.
    unsafe { DefSubclassProc(window, msg, w, l) }
}

pub(super) fn attach(window: &Window, cx: &mut Context<Board>) -> Option<Rc<Tablet>> {
    let RawWindowHandle::Win32(handle) = HasWindowHandle::window_handle(window).ok()?.as_raw()
    else {
        return None;
    };
    let key = handle.hwnd.get() as usize;
    let (tx, mut rx) = channel(32);
    let tablet = Rc::new(Tablet::new(tx));
    // SAFETY: GPUI supplies a live HWND for this UI thread. The static
    // callback removes itself during WM_NCDESTROY and holds no raw state.
    if unsafe { SetWindowSubclass(key as HWND, Some(dispatch), key, 0) } == 0 {
        return None;
    }
    WINDOWS.with_borrow_mut(|map| map.insert(key, Rc::downgrade(&tablet)));
    cx.spawn_in(window, async move |board, cx| {
        while let Some(events) = rx.recv().await {
            if board
                .update_in(cx, |b, w, cx| {
                    for event in events {
                        if event.kind == "pointerdown"
                            && (b.native.dialog.is_some()
                                || b.view.tool != super::Tool::Draw
                                || b.view.space)
                        {
                            continue;
                        }
                        b.pointer(event, w, cx);
                    }
                })
                .is_err()
            {
                break;
            }
        }
    })
    .detach();
    Some(tablet)
}

// Feed the smoke test through the ordinary queue and shared brush engine,
// without injecting any system input or requiring a physical tablet.
pub(super) fn smoke_test(board: &mut Board, window: &Window, cx: &mut Context<Board>) {
    let (tx, mut rx) = channel(4);
    let tablet = Tablet::new(tx);
    let canvas = board.view.bounds(window);
    tablet.viewport(Some(canvas), 1.);
    let mut info = POINTER_PEN_INFO::default();
    info.pointerInfo.pointerType = PT_PEN;
    info.pointerInfo.pointerId = 17;
    info.pointerInfo.pointerFlags = POINTER_FLAG_INCONTACT;
    info.pointerInfo.ptPixelLocation = POINT {
        x: f32::from(canvas.center().x).round() as i32,
        y: f32::from(canvas.center().y).round() as i32 - 80,
    };
    info.penMask = PEN_MASK_PRESSURE;
    let scale = super::SIDE as f32 / f32::from(canvas.size.width);
    let x =
        ((info.pointerInfo.ptPixelLocation.x as f32 - f32::from(canvas.origin.x)) * scale) as u32;
    let y =
        ((info.pointerInfo.ptPixelLocation.y as f32 - f32::from(canvas.origin.y)) * scale) as u32;
    board.brush.diameter = 32.;
    let mut painted = [255; 3];
    for erase in [false, true] {
        info.pressure = if erase { 1024 } else { 512 };
        info.penFlags = if erase { PEN_FLAG_INVERTED } else { 0 };
        assert!(tablet.begin(&info, POINT::default()));
        tablet.finish(true);
        while let Ok(events) = rx.try_recv() {
            for event in events {
                board.pointer(event, window, cx);
            }
        }
        let color = board.session.drawing.color(x, y);
        if erase {
            assert_eq!(color, [255; 3]);
        } else {
            // Pressure modulates opacity as well as diameter. Pixel-center
            // coverage can change the rounded half-opacity result by one.
            for (channel, source) in color.into_iter().zip(board.brush.color) {
                assert!(channel.abs_diff(127 + source / 2) <= 1);
            }
            painted = color;
        }
        assert_eq!(board.session.drawing.color(x + 10, y), [255; 3]);
    }
    board.edit(false, cx);
    assert_eq!(board.session.drawing.color(x, y), painted);
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample(time: u32, pressure: u32) -> POINTER_PEN_INFO {
        let mut info = POINTER_PEN_INFO::default();
        info.pointerInfo.pointerType = PT_PEN;
        info.pointerInfo.pointerId = 8;
        info.pointerInfo.pointerFlags = POINTER_FLAG_INCONTACT;
        info.pointerInfo.dwTime = time;
        info.pointerInfo.ptPixelLocation = POINT { x: -299, y: 362 };
        info.penMask = PEN_MASK_PRESSURE;
        info.pressure = pressure;
        info
    }

    fn viewport() -> Bounds<Pixels> {
        Bounds {
            origin: point(px(50.), px(60.)),
            size: gpui::size(px(300.), px(300.)),
        }
    }

    #[test]
    fn scales_coordinates_and_reverses_history_without_losing_pressure() {
        let (tx, mut rx) = channel(4);
        let tablet = Tablet::new(tx);
        let origin = POINT { x: 600, y: -120 };
        let first = sample(u32::MAX - 1, 256);
        assert!(!tablet.begin(&first, origin));
        tablet.viewport(Some(viewport()), 2.);
        assert!(!tablet.begin(&first, POINT::default()));
        assert!(tablet.begin(&first, origin));
        let down = rx.try_recv().unwrap().remove(0);
        assert_eq!(down.precise_position(), (150.5, 121.));
        assert_eq!(down.pointer_type(), "pen");
        assert_eq!(down.pressure(), 0.25);
        assert_eq!(down.buttons(), 1);
        assert!(!tablet.begin(&first, origin));
        let mut stale = sample(0, 4);
        stale.pointerInfo.pointerId = 7;
        let mut tip = sample(1, 512);
        tip.penFlags = PEN_FLAG_ERASER;
        let mut invalid = sample(2, 1024);
        invalid.pointerInfo.pointerFlags |= POINTER_FLAG_CANCELED;
        let mut last = sample(3, 2000);
        last.penFlags = PEN_FLAG_INVERTED;
        tablet.moves(
            tablet.active.get().unwrap(),
            &[last, invalid, tip, stale],
            origin,
        );
        let batch = rx.try_recv().unwrap();
        assert_eq!(batch.len(), 2);
        assert_eq!(batch[0].time_stamp(), 3.);
        assert_eq!(batch[1].time_stamp(), 5.);
        assert_eq!(batch[0].pressure(), 0.5);
        assert_eq!(batch[1].pressure(), 1.);
        for event in batch {
            assert_eq!(event.pointer_id(), down.pointer_id());
            assert_eq!(event.buttons(), 32);
        }
        tablet.finish(true);
        let end = rx.try_recv().unwrap().remove(0);
        assert_eq!(end.type_(), "pointerup");
        assert_eq!(end.buttons(), 0);
        assert_eq!(end.pointer_id(), down.pointer_id());
    }

    #[test]
    fn preserves_cancellation_under_backpressure_and_ignores_other_devices() {
        let (tx, mut rx) = channel(3);
        let tablet = Tablet::new(tx);
        tablet.viewport(Some(viewport()), 2.);
        let origin = POINT { x: 600, y: -120 };
        let mut input = sample(1, 0);
        input.penMask = 0;
        input.pointerInfo.pointerType = 2;
        assert!(!tablet.begin(&input, origin));
        input.pointerInfo.pointerType = PT_PEN;
        assert!(tablet.begin(&input, origin));
        let contact = tablet.active.get().unwrap();
        for i in 0..100 {
            input.pointerInfo.dwTime = i + 1;
            tablet.moves(contact, &[input], origin);
        }
        let hwnd = std::ptr::null_mut();
        tablet.message(hwnd, WM_POINTERCAPTURECHANGED, 9);
        assert!(tablet.active.get().is_some());
        tablet.message(hwnd, WM_POINTERCAPTURECHANGED, 8);
        tablet.message(hwnd, WM_KILLFOCUS, 0);
        assert!(tablet.active.get().is_none());
        assert_eq!(rx.try_recv().unwrap()[0].pressure(), 1.);
        assert_eq!(rx.try_recv().unwrap()[0].type_(), "pointermove");
        let last = rx.try_recv().unwrap();
        assert_eq!(last.len(), 2);
        assert_eq!(last[0].type_(), "pointermove");
        assert_eq!(last[0].time_stamp(), 99.);
        assert_eq!(last[1].type_(), "pointercancel");
        assert!(rx.try_recv().is_err());
    }

    #[test]
    fn short_pen_packets_stay_inline_and_catch_up_before_release() {
        let (tx, mut rx) = channel(3);
        let tablet = Tablet::new(tx);
        tablet.viewport(Some(viewport()), 2.);
        let origin = POINT { x: 600, y: -120 };
        assert!(tablet.begin(&sample(0, 1), origin));
        let contact = tablet.active.get().unwrap();
        tablet.moves(contact, &[sample(1, 1)], origin);
        tablet.moves(contact, &[sample(2, 1)], origin);
        assert!(!rx.try_recv().unwrap().spilled());
        assert!(!rx.try_recv().unwrap().spilled());
        tablet.moves(contact, &[sample(5, 1), sample(4, 1), sample(3, 1)], origin);
        let packet = rx.try_recv().unwrap();
        assert!(!packet.spilled());
        assert_eq!(
            packet
                .iter()
                .map(PointerEvent::time_stamp)
                .collect::<Vec<_>>(),
            [2., 3., 4., 5.]
        );
        tablet.finish(true);
        let packet = rx.try_recv().unwrap();
        assert_eq!(packet.len(), 1);
        assert_eq!(packet[0].type_(), "pointerup");
    }
}
