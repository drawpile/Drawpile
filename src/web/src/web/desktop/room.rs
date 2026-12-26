// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::{checkpoint::Incoming, wire};
use futures_util::{SinkExt, StreamExt};
use std::time::Duration;
use tokio::sync::mpsc;
use tokio_tungstenite::tungstenite::{Message, client::IntoClientRequest};

pub(in crate::web) struct Connection {
    pub(in crate::web) base_owner: u64,
    endpoint: String,
    key: String,
    sender: Option<mpsc::Sender<Vec<u8>>>,
    status: &'static str,
    flushing: bool,
    retry: u32,
    checkpoint: bool,
}

fn endpoint(input: &str) -> Option<String> {
    // Plaintext connections are restricted to loopback until a TLS backend is selected.
    let (port, room) = input.split_once('/').unwrap_or(("8080", input));
    let port = port.parse::<u16>().ok()?;
    if port == 0
        || room.is_empty()
        || room.len() > 64
        || !room
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_'))
    {
        return None;
    }
    Some(format!("127.0.0.1:{port}/ws/{room}"))
}

async fn transport(
    url: String,
    key: String,
    mut outgoing: mpsc::Receiver<Vec<u8>>,
    incoming: mpsc::Sender<Message>,
) -> Result<(), Box<dyn std::error::Error>> {
    let mut request = url.into_client_request()?;
    let host = request.uri().authority().unwrap().to_string();
    request
        .headers_mut()
        .insert("Origin", format!("http://{host}").parse()?);
    let stream = tokio::net::TcpStream::connect(host).await?;
    stream.set_nodelay(true)?;
    let (mut socket, _) = tokio_tungstenite::client_async(request, stream).await?;
    socket.send(Message::Text(key.into())).await?;
    loop {
        tokio::select! {
            bytes = outgoing.recv() => {
                let Some(bytes) = bytes else {break};
                socket.send(Message::Binary(bytes.into())).await?;
            }
            msg = socket.next() => {
                let Some(msg) = msg else {break};
                match msg? {
                    msg @ (Message::Text(_) | Message::Binary(_)) => incoming.send(msg).await?,
                    Message::Ping(_) => socket.flush().await?,
                    msg @ Message::Close(_) => {incoming.send(msg).await?;break;}
                    _ => {}
                }
            }
        }
    }
    Ok(())
}

impl Board {
    pub(super) fn join_room(&mut self, input: &str, cx: &mut Context<Self>) {
        let Some(endpoint) = endpoint(input) else {
            self.dialog(
                Dialog::Notice("Use --room=8080/room-name".into()),
                String::new(),
                cx,
            );
            return;
        };
        let mut bytes = [0u8; 32];
        getrandom::fill(&mut bytes).expect("generate room key");
        self.connection = Some(Connection {
            base_owner: 0,
            endpoint,
            key: bytes.iter().map(|b| format!("{b:02x}")).collect(),
            sender: None,
            status: "Connecting",
            flushing: false,
            retry: 0,
            checkpoint: true,
        });
        self.connect(cx);
    }

    fn connect(&mut self, cx: &mut Context<Self>) {
        let conn = self.connection.as_mut().unwrap();
        let url = format!(
            "ws://{}?epoch={}&offset={}&checkpoint={}&packed=true",
            conn.endpoint,
            self.session.epoch,
            self.session.offset,
            conn.checkpoint && self.session.pending_count() == 0
        );
        let key = conn.key.clone();
        let (sender, outgoing) = mpsc::channel(32);
        let (incoming, mut receiver) = mpsc::channel(8);
        conn.sender = Some(sender);
        std::thread::spawn(move || {
            let runtime = tokio::runtime::Builder::new_current_thread()
                .enable_all()
                .build()
                .unwrap();
            if let Err(error) = runtime.block_on(transport(url, key, outgoing, incoming)) {
                eprintln!("Room disconnected: {error}");
            }
        });
        cx.spawn(async move |board, app| {
            let mut parts = None;
            let mut unavailable = false;
            while let Some(msg) = receiver.recv().await {
                if let Message::Close(reason) = msg {
                    unavailable = reason.is_some_and(|r| u16::from(r.code) == 1008);
                    break;
                }
                let Ok(Some(())) =
                    board.update(app, |b, cx| b.receive_message(msg, &mut parts, cx))
                else {
                    break;
                };
            }
            drop(receiver);
            let Ok(delay) = board.update(app, |b, cx| {
                let conn = b.connection.as_mut().unwrap();
                conn.sender = None;
                conn.status = if unavailable {
                    "Room unavailable"
                } else {
                    "Reconnecting"
                };
                let delay = 500u64 << conn.retry.min(5);
                conn.retry += 1;
                b.session.reconnect();
                cx.notify();
                delay
            }) else {
                return;
            };
            if !unavailable {
                app.background_executor()
                    .timer(Duration::from_millis(delay))
                    .await;
                let _ = board.update(app, |b, cx| b.connect(cx));
            }
        })
        .detach();
    }

    fn receive_message(
        &mut self,
        msg: Message,
        parts: &mut Option<Incoming>,
        cx: &mut Context<Self>,
    ) -> Option<()> {
        let conn = self.connection.as_mut()?;
        match msg {
            Message::Text(text) => {
                let mut fields = text.split(':').map(str::parse::<u64>);
                let client = fields.next()?.ok()?;
                conn.base_owner = fields.next()?.ok()?;
                self.session.identify(client, fields.next()?.ok()?);
            }
            Message::Binary(bytes)
                if parts.is_some() || bytes.get(12) == Some(&crate::checkpoint::TAG) =>
            {
                conn.checkpoint = false;
                if let Some(state) = parts {
                    state.push(&bytes)?;
                } else {
                    *parts = Some(Incoming::start(&bytes)?);
                }
                if parts.as_ref()?.complete() {
                    parts.take()?.install(&mut self.session, &mut self.dirty)?;
                    conn.checkpoint = true;
                }
            }
            Message::Binary(bytes) => {
                let sync = wire::decode_sync(&bytes)?;
                let connected = conn.status == "Connected";
                let ready = sync.ready;
                let redraw = self.session.receive(sync, &mut self.dirty)?;
                if !connected && ready {
                    conn.status = "Connected";
                    conn.retry = 0;
                    self.flush(cx);
                    cx.notify();
                } else if connected && redraw {
                    cx.notify();
                }
            }
            _ => return None,
        }
        Some(())
    }

    pub(in crate::web) fn flush(&mut self, cx: &mut Context<Self>) {
        let Some(conn) = &self.connection else { return };
        if conn.status != "Connected" {
            return;
        }
        let Some(sender) = &conn.sender else { return };
        self.session
            .flush(|batch| sender.try_send(wire::encode_batch(batch)).is_ok());
        if self.session.has_unsent() {
            self.schedule_flush(cx);
        }
    }

    pub(in crate::web) fn schedule_flush(&mut self, cx: &mut Context<Self>) {
        let Some(conn) = &mut self.connection else {
            return;
        };
        if conn.flushing || conn.status != "Connected" {
            return;
        }
        conn.flushing = true;
        let timer = cx.background_executor().timer(Duration::from_millis(8));
        cx.spawn(async move |board, app| {
            timer.await;
            let _ = board.update(app, |b, cx| {
                b.connection.as_mut().unwrap().flushing = false;
                b.flush(cx);
            });
        })
        .detach();
    }

    pub(in crate::web) fn status(&self) -> String {
        self.connection
            .as_ref()
            .map_or("Local", |conn| conn.status)
            .into()
    }

    pub(in crate::web) fn share(&mut self, cx: &mut Context<Self>) {
        if let Some((host, room)) = self
            .connection
            .as_ref()
            .and_then(|conn| conn.endpoint.split_once("/ws/"))
        {
            cx.write_to_clipboard(gpui::ClipboardItem::new_string(format!(
                "http://{host}/?room={room}"
            )));
            self.dialog(
                Dialog::Notice("Local room link copied.".into()),
                String::new(),
                cx,
            );
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn loopback_room_round_trip() {
        let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let port = listener.local_addr().unwrap().port();
        let url = format!(
            "ws://{}?epoch=0&offset=0&checkpoint=true",
            endpoint(&format!("{port}/room")).unwrap()
        );
        let (tx, outgoing) = mpsc::channel(1);
        let (incoming, mut rx) = mpsc::channel(1);
        let client = transport(url, "a".repeat(64), outgoing, incoming);
        let server = async {
            let (socket, _) = listener.accept().await.unwrap();
            let mut socket = tokio_tungstenite::accept_async(socket).await.unwrap();
            assert_eq!(
                socket.next().await.unwrap().unwrap(),
                Message::Text("a".repeat(64).into())
            );
            socket.send(Message::Ping(vec![42].into())).await.unwrap();
            assert_eq!(
                socket.next().await.unwrap().unwrap(),
                Message::Pong(vec![42].into())
            );
            socket.send(Message::Text("5:5:0".into())).await.unwrap();
            let Message::Binary(batch) = socket.next().await.unwrap().unwrap() else {
                panic!()
            };
            let response = wire::encode_sync(1, 0, true, std::iter::once(batch.as_ref()));
            socket.send(Message::Binary(response.into())).await.unwrap();
            socket.close(None).await.unwrap();
        };
        let editor = async {
            assert_eq!(rx.recv().await, Some(Message::Text("5:5:0".into())));
            let mut replica = Replica::new(5);
            let mut dirty = BTreeSet::new();
            replica.enqueue(Command::AddLayer(77), &mut dirty);
            replica.flush(|batch| tx.try_send(wire::encode_batch(batch)).is_ok());
            let Some(Message::Binary(bytes)) = rx.recv().await else {
                panic!()
            };
            replica
                .receive(wire::decode_sync(&bytes).unwrap(), &mut dirty)
                .unwrap();
            assert!(replica.drawing.layer(77).is_some());
            assert_eq!(replica.pending_count(), 0);
            assert!(matches!(rx.recv().await, Some(Message::Close(_))));
        };
        tokio::time::timeout(Duration::from_secs(5), async {
            let (result, (), ()) = tokio::join!(client, server, editor);
            result.unwrap();
        })
        .await
        .unwrap();
    }

    #[test]
    fn only_local_rooms() {
        assert_eq!(
            endpoint("8089/abc-12").as_deref(),
            Some("127.0.0.1:8089/ws/abc-12")
        );
        for input in ["", "host/room", "8080/a/b", "a?b", "0/test", "8089/"] {
            assert!(endpoint(input).is_none());
        }
    }
}
