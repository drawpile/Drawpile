// SPDX-License-Identifier: GPL-3.0-or-later
#[cfg(target_arch = "wasm32")]
fn main() {}

#[cfg(not(target_arch = "wasm32"))]
mod server {
    mod history;
    mod snapshots;
    mod store;
    use axum::{
        Router,
        body::Bytes,
        extract::{
            Path, Query, State, WebSocketUpgrade,
            ws::{Message, WebSocket},
        },
        http::{HeaderMap, StatusCode, header},
        response::{IntoResponse, Response},
        routing::get,
    };
    use drawpile_web::{
        document::{Document, LayerChange, MAX_LAYERS},
        session::{Batch, Command},
        wire,
    };
    use serde::Deserialize;
    use sha2::{Digest, Sha256};
    use std::{
        collections::HashMap,
        sync::Arc,
        time::{Duration, SystemTime, UNIX_EPOCH},
    };
    use tokio::sync::{Mutex, Semaphore, mpsc, watch};

    const MAX_ROOMS: usize = 128;
    const MAX_FRAME: usize = 16 * 1024;

    type Rooms = Arc<Mutex<HashMap<String, RoomHandle>>>;
    #[derive(Clone)]
    struct RoomHandle {
        state: Arc<Mutex<Room>>,
        queue: mpsc::Sender<Submission>,
    }

    struct Submission {
        batch: Batch,
        reject: mpsc::Sender<()>,
    }
    #[derive(Clone)]
    struct Server {
        rooms: Rooms,
        db: Arc<redb::Database>,
        snapshots: snapshots::Budget,
    }

    struct Room {
        epoch: u64,
        history: history::History,
        history_bytes: usize,
        frames: HashMap<usize, Bytes>,
        last_id: HashMap<u64, u64>,
        base_owner: u64,
        layout: Document,
        updated: watch::Sender<usize>,
        snapshot: Option<Arc<snapshots::Snapshot>>,
    }

    impl Room {
        fn new() -> Self {
            Self {
                epoch: SystemTime::now()
                    .duration_since(UNIX_EPOCH)
                    .unwrap()
                    .as_micros() as u64,
                history: history::History::default(),
                history_bytes: 0,
                frames: HashMap::new(),
                last_id: HashMap::new(),
                base_owner: 0,
                layout: Document::default(),
                updated: watch::channel(0).0,
                snapshot: None,
            }
        }

        fn append(&mut self, batch: Batch) -> bool {
            let encoded = wire::encode_batch(&batch);
            self.append_encoded(batch, encoded)
        }

        fn append_encoded(&mut self, batch: Batch, encoded: Vec<u8>) -> bool {
            if !batch.valid() {
                return false;
            }
            if self
                .last_id
                .get(&batch.client)
                .is_some_and(|id| batch.id <= *id)
            {
                return true;
            }
            if self.history.len() >= wire::MAX_BATCHES {
                return false;
            }
            self.last_id.insert(batch.client, batch.id);
            for command in &batch.commands {
                update_layers(&mut self.layout, batch.client, command);
            }
            self.history_bytes += encoded.len() + 2;
            self.history.push(&encoded);
            self.frames.clear();
            true
        }

        // All subscribers at the same cursor can share the same immutable
        // WebSocket payload until the next commit changes the live edge.
        fn frame(&mut self, offset: usize) -> (usize, Bytes) {
            let end = (offset + wire::SYNC_LIMIT).min(self.history.len());
            if let Some(frame) = self.frames.get(&offset) {
                return (end, frame.clone());
            }
            let frame = Bytes::from(wire::encode_sync(
                self.epoch,
                offset,
                end == self.history.len(),
                self.history.window(offset..end).iter(),
            ));
            // Limit the cache even if many peers are replaying different offsets.
            if self.frames.len() < 16 && frame.len() <= 64 * 1024 {
                self.frames.insert(offset, frame.clone());
            }
            (end, frame)
        }
    }

    // Keep a metadata-only document in the writer. Reusing the same layer
    // operations keeps lock, order, duplication and merge rules in sync.
    fn update_layers(layout: &mut Document, client: u64, command: &Command) {
        if matches!(
            command,
            Command::AddLayer(_) | Command::ChangeLayer(..) | Command::Clear
        ) {
            command.apply(layout, client, &mut Default::default());
        }
    }

    fn authorized(layout: &mut Document, base_owner: u64, batch: &Batch) -> bool {
        let client = batch.client;
        let mut changes = None;
        for command in &batch.commands {
            let current = changes.as_ref().unwrap_or(layout);
            let owns = |id| current.owned_by(id, client, base_owner);
            let allowed = match command {
                Command::AddLayer(id) => {
                    current.layers.len() < MAX_LAYERS && current.layer(*id).is_none()
                }
                Command::ChangeLayer(id, LayerChange::Duplicate(new)) => {
                    owns(*id)
                        && *new != 0
                        && current.layers.len() < MAX_LAYERS
                        && current.layer(*new).is_none()
                }
                Command::ChangeLayer(id, LayerChange::MergeDown(below)) => {
                    id != below && owns(*id) && owns(*below)
                }
                Command::ChangeLayer(id, LayerChange::Remove) => {
                    owns(*id) && current.layers.len() > 1
                }
                Command::LayerPoint(id, ..)
                | Command::Raster(id, _)
                | Command::Paste(id, _)
                | Command::Rename(id, _)
                | Command::ChangeLayer(id, _) => owns(*id),
                Command::Point(..) => owns(0),
                Command::Copy(id, _) => current.layer(*id).is_some(),
                Command::End | Command::Undo | Command::Redo => true,
                Command::Clear => false,
            };
            if !allowed {
                return false;
            }
            if matches!(command, Command::AddLayer(_) | Command::ChangeLayer(..)) {
                let next = changes.get_or_insert_with(|| layout.clone());
                update_layers(next, client, command);
            }
        }
        if let Some(next) = changes {
            *layout = next;
        }
        true
    }

    impl RoomHandle {
        fn start(room: Room, log: store::RoomLog, budget: snapshots::Budget) -> Self {
            // A restored history may need several frames before the next live edit.
            room.updated.send_replace(room.history.len());
            let state = Arc::new(Mutex::new(room));
            let (queue, receiver) = mpsc::channel(256);
            tokio::spawn(snapshots::build(state.clone(), budget));
            tokio::spawn(write_room(state.clone(), log, receiver));
            Self { state, queue }
        }
    }

    // One writer orders the room. Drain only currently queued work, without a
    // batching delay, and release the room lock while redb commits the group.
    async fn write_room(
        state: Arc<Mutex<Room>>,
        log: store::RoomLog,
        mut queue: mpsc::Receiver<Submission>,
    ) {
        const COMMIT_LIMIT: usize = 128;
        let mut submissions = Vec::with_capacity(COMMIT_LIMIT);
        let mut group = Vec::with_capacity(COMMIT_LIMIT);
        let mut latest = HashMap::with_capacity(COMMIT_LIMIT);
        while queue.recv_many(&mut submissions, COMMIT_LIMIT).await > 0 {
            let room = state.lock().await;
            let mut layout = room.layout.clone();
            latest.clear();
            for Submission { batch, reject } in submissions.drain(..) {
                let id = latest
                    .entry(batch.client)
                    .or_insert_with(|| room.last_id.get(&batch.client).copied().unwrap_or(0));
                if batch.id <= *id {
                    continue;
                }
                if !authorized(&mut layout, room.base_owner, &batch) {
                    let _ = reject.try_send(());
                    continue;
                }
                *id = batch.id;
                group.push(batch);
            }
            if group.is_empty() {
                continue;
            }
            let offset = room.history.len();
            let epoch = room.epoch;
            let base_owner = room.base_owner;
            if offset + group.len() > wire::MAX_BATCHES {
                room.updated.send_replace(usize::MAX);
                return;
            }
            let remaining = wire::MAX_LOG_BYTES.saturating_sub(room.history_bytes);
            drop(room);
            let log = log.clone();
            let result = tokio::task::spawn_blocking(move || {
                let encoded = group.iter().map(wire::encode_batch).collect::<Vec<_>>();
                // Check the whole commit before touching redb. Old rooms above
                // the byte budget are still readable through RoomLog::load.
                if encoded.iter().map(|b| b.len() + 2).sum::<usize>() > remaining {
                    return Err(std::io::Error::other("room log full"));
                }
                log.save(epoch, base_owner, offset, &encoded)?;
                std::io::Result::Ok((group, encoded))
            })
            .await;
            let mut room = state.lock().await;
            match result {
                Ok(Ok((batches, encoded))) => {
                    group = batches;
                    for (batch, bytes) in group.drain(..).zip(encoded) {
                        room.append_encoded(batch, bytes);
                    }
                    room.updated.send_replace(room.history.len());
                }
                error => {
                    eprintln!("Unable to store room history: {error:?}");
                    room.updated.send_replace(usize::MAX);
                    return;
                }
            }
        }
    }

    #[test]
    fn permissions_are_checked_for_every_command_in_commit_order() {
        use drawpile_web::raster::{Bucket, Raster};
        let mut layout = Document::default();
        let batch = |client, commands| Batch {
            client,
            id: 1,
            commands,
        };
        let allowed = |layout: &mut Document, client, commands| {
            authorized(layout, 1, &batch(client, commands))
        };
        assert!(allowed(
            &mut layout,
            1,
            vec![Command::ChangeLayer(0, LayerChange::Duplicate(10))]
        ));
        assert!(layout.owned_by(10, 1, 1));
        assert!(allowed(
            &mut layout,
            2,
            vec![Command::AddLayer(20), Command::Rename(20, "Mine".into())]
        ));
        for command in [
            Command::Clear,
            Command::Rename(0, "Foreign".into()),
            Command::Raster(10, Raster::Bucket(Bucket::exact(0, 0, [125, 0, 255]))),
            Command::ChangeLayer(10, LayerChange::Remove),
            Command::ChangeLayer(10, LayerChange::Duplicate(30)),
            Command::ChangeLayer(20, LayerChange::MergeDown(10)),
            Command::ChangeLayer(0, LayerChange::Visible(false)),
            Command::ChangeLayer(
                10,
                LayerChange::Blend(drawpile_web::document::Blend::Overlay),
            ),
            Command::LayerPoint(
                0,
                Default::default(),
                drawpile_web::drawing::Sample {
                    x: 1.,
                    y: 1.,
                    pressure: 1.,
                },
            ),
        ] {
            assert!(!allowed(
                &mut layout,
                2,
                vec![Command::AddLayer(30), command]
            ));
            assert!(layout.layer(30).is_none());
        }
        assert!(allowed(
            &mut layout,
            1,
            vec![Command::ChangeLayer(10, LayerChange::MergeDown(0))]
        ));
        assert!(layout.layer(10).is_none());
        assert!(allowed(&mut layout, 2, vec![Command::Undo, Command::Redo]));
    }

    #[test]
    fn room_rejects_bad_batches_and_ignores_retries() {
        use drawpile_web::session::Command;
        let mut room = Room::new();
        let batch = Batch {
            client: 1,
            id: 1,
            commands: vec![Command::End],
        };
        assert!(room.append(batch.clone()));
        assert!(room.append(batch.clone()));
        assert!(!room.append(Batch {
            id: 2,
            commands: vec![],
            ..batch.clone()
        }));
        assert_eq!(room.history.len(), 1);
        assert_eq!(
            room.history_bytes,
            room.history.window(0..1).iter().next().unwrap().len() + 2
        );
        let (end, frame) = room.frame(0);
        assert_eq!(end, 1);
        assert_eq!(room.frame(0).1.as_ptr(), frame.as_ptr());
        assert!(room.append(Batch { id: 2, ..batch }));
        let (end, next) = room.frame(0);
        assert_eq!(end, 2);
        assert_eq!(wire::decode_sync(&next).unwrap().batches.len(), 2);
        assert_eq!(wire::decode_sync(&frame).unwrap().batches.len(), 1);
    }

    #[derive(Deserialize)]
    struct Cursor {
        epoch: u64,
        offset: usize,
        #[serde(default)]
        checkpoint: bool,
        #[serde(default)]
        packed: bool,
    }

    async fn outgoing(state: &Mutex<Room>, offset: usize, catchup_to: usize) -> (usize, Bytes) {
        let mut room = state.lock().await;
        let end = (offset + wire::REPLAY_LIMIT)
            .min(catchup_to.saturating_sub(1))
            .min(room.history.len().saturating_sub(1));
        // Always finish with a normal frame. Never coalesce live updates,
        // even if a connected client falls behind during a complex edit.
        if end <= offset + wire::SYNC_LIMIT {
            return room.frame(offset);
        }
        let epoch = room.epoch;
        let page = room.history.window(offset..end);
        let count = wire::replay_prefix(page.iter());
        if count <= wire::SYNC_LIMIT {
            return room.frame(offset);
        }
        drop(room);
        if let Some(bytes) = wire::encode_replay(epoch, offset, page.iter().take(count)) {
            (offset + count, Bytes::from(bytes))
        } else {
            state.lock().await.frame(offset)
        }
    }

    #[tokio::test]
    async fn packed_catchup_respects_the_negotiated_cursor_and_live_edge() {
        let mut room = Room::new();
        let n = wire::REPLAY_LIMIT * 2 + 1;
        for i in 1..=n {
            assert!(room.append(Batch {
                client: 1,
                id: i as u64,
                commands: vec![Command::End]
            }));
        }
        let state = Mutex::new(room);
        assert_eq!(outgoing(&state, 0, 0).await.0, wire::SYNC_LIMIT);
        assert_eq!(
            outgoing(&state, 0, wire::SYNC_LIMIT + 1).await.0,
            wire::SYNC_LIMIT
        );
        assert_eq!(
            outgoing(&state, 0, wire::REPLAY_LIMIT).await.0,
            wire::REPLAY_LIMIT - 1
        );
        let (end, bytes) = outgoing(&state, 0, n).await;
        assert_eq!(end, wire::REPLAY_LIMIT);
        let sync = wire::decode_sync(&bytes).unwrap();
        assert!(!sync.ready);
        assert_eq!(sync.batches.len(), end);
        assert_eq!(outgoing(&state, end, end).await.0, end + wire::SYNC_LIMIT);
        let (end, bytes) = outgoing(&state, n - 1, n).await;
        assert_eq!(end, n);
        assert!(wire::decode_sync(&bytes).unwrap().ready);
    }

    async fn upgrade(
        State(server): State<Server>,
        Path(name): Path<String>,
        Query(cursor): Query<Cursor>,
        headers: HeaderMap,
        ws: WebSocketUpgrade,
    ) -> Response {
        let origin = headers.get(header::ORIGIN).and_then(|s| s.to_str().ok());
        let host = headers.get(header::HOST).and_then(|s| s.to_str().ok());
        if !host.is_some_and(|host| {
            origin == Some(&format!("https://{host}")) || origin == Some(&format!("http://{host}"))
        }) {
            return StatusCode::FORBIDDEN.into_response();
        }
        if name.is_empty()
            || name.len() > 64
            || !name
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
        {
            return StatusCode::BAD_REQUEST.into_response();
        }
        let mut rooms = server.rooms.lock().await;
        if rooms.len() >= MAX_ROOMS && !rooms.contains_key(&name) {
            return StatusCode::SERVICE_UNAVAILABLE.into_response();
        }
        let log = store::RoomLog {
            name: name.clone(),
            db: server.db,
        };
        let room = if let Some(room) = rooms.get(&name).filter(|room| !room.queue.is_closed()) {
            room.clone()
        } else {
            let reader = log.clone();
            let Ok(Ok(loaded)) = tokio::task::spawn_blocking(move || reader.load()).await else {
                return StatusCode::INTERNAL_SERVER_ERROR.into_response();
            };
            let room = RoomHandle::start(loaded, log, server.snapshots);
            rooms.insert(name, room.clone());
            room
        };
        ws.max_message_size(MAX_FRAME)
            .max_frame_size(MAX_FRAME)
            .on_upgrade(move |socket| connection(socket, room, cursor))
    }

    async fn connection(mut socket: WebSocket, room: RoomHandle, cursor: Cursor) {
        let Ok(Some(Ok(Message::Text(key)))) =
            tokio::time::timeout(Duration::from_secs(5), socket.recv()).await
        else {
            return;
        };
        if key.len() != 64 || !key.bytes().all(|byte| byte.is_ascii_hexdigit()) {
            return;
        }
        // Only the public identifier appears in the shared log.
        let hash = Sha256::digest(key.as_bytes());
        let client = u64::from_le_bytes(hash[..8].try_into().unwrap()).max(1);
        let (mut updates, mut offset, snapshot, identity) = {
            let mut room = room.state.lock().await;
            if room.base_owner == 0 && room.history.len() == 0 {
                room.base_owner = client;
            }
            let last = room.last_id.get(&client).copied().unwrap_or(0);
            let identity = format!("{client}:{}:{last}", room.base_owner);
            let mut offset = if cursor.epoch == room.epoch && cursor.offset <= room.history.len() {
                cursor.offset
            } else {
                0
            };
            let snapshot = if cursor.checkpoint && cursor.epoch == 0 && cursor.offset == 0 {
                room.snapshot.as_ref().map(|snapshot| {
                    offset = snapshot.offset;
                    snapshot.clone()
                })
            } else {
                None
            };
            (room.updated.subscribe(), offset, snapshot, identity)
        };
        if socket.send(Message::Text(identity.into())).await.is_err() {
            return;
        }
        let (reject, mut rejected) = mpsc::channel(1);
        if let Some(snapshot) = snapshot {
            for part in 0..snapshot.parts() {
                let Some(data) = snapshot.payload(part).await else {
                    if part != 0 {
                        return;
                    }
                    offset = 0;
                    break;
                };
                let send = socket.send(Message::Binary(data));
                if !matches!(
                    tokio::time::timeout(Duration::from_secs(10), send).await,
                    Ok(Ok(()))
                ) {
                    return;
                }
            }
        }
        let mut initial = true;
        let catchup_to = if cursor.packed { *updates.borrow() } else { 0 };
        let mut ping = tokio::time::interval(Duration::from_secs(20));
        ping.tick().await;
        let mut last_seen = tokio::time::Instant::now();
        loop {
            let latest = *updates.borrow_and_update();
            if latest == usize::MAX {
                break;
            }
            if initial || latest > offset {
                let (end, frame) = outgoing(&room.state, offset, catchup_to).await;
                let message = Message::Binary(frame);
                offset = end;
                initial = false;
                if !matches!(
                    tokio::time::timeout(Duration::from_secs(10), socket.send(message)).await,
                    Ok(Ok(()))
                ) {
                    return;
                }
                continue;
            }
            tokio::select! {
                _ = rejected.recv() => break,
                result = updates.changed() => if result.is_err() { return; },
                _ = ping.tick() => {
                    if last_seen.elapsed() > Duration::from_secs(60) || socket.send(Message::Ping(Vec::new().into())).await.is_err() {
                        return;
                    }
                },
                msg = socket.recv() => {
                    last_seen = tokio::time::Instant::now();
                    match msg {
                        Some(Ok(Message::Binary(bytes))) => {
                            let Some(batch) = wire::decode_batch(&bytes) else { break };
                            if batch.client != client { break; }
                            if room.queue.send(Submission { batch, reject: reject.clone() }).await.is_err() { break; }
                        }
                        Some(Ok(Message::Pong(_) | Message::Ping(_))) => {}
                        Some(Ok(Message::Text(_))) => break,
                        _ => return,
                    }
                }
            }
        }
        let _ = socket
            .send(Message::Close(Some(axum::extract::ws::CloseFrame {
                code: 1008,
                reason: "Invalid operation or room full".into(),
            })))
            .await;
    }

    fn asset(
        dist: &std::path::Path,
        name: &'static str,
        mime: &'static str,
    ) -> std::io::Result<axum::routing::MethodRouter<Server>> {
        let bytes = Bytes::from(std::fs::read(dist.join(name))?);
        let gzip = if name == "index.html" {
            None
        } else {
            Some(Bytes::from(std::fs::read(dist.join(format!("{name}.gz")))?))
        };
        Ok(get(move |headers: HeaderMap| async move {
            let accepts_gzip = headers
                .get(header::ACCEPT_ENCODING)
                .and_then(|v| v.to_str().ok())
                .is_some_and(|v| v.split(',').any(|part| part.trim() == "gzip"));
            let compressed = gzip.filter(|_| accepts_gzip);
            let encoded = compressed.is_some();
            let mut response = (
                [
                    (header::CONTENT_TYPE, mime),
                    (
                        header::HeaderName::from_static("cross-origin-opener-policy"),
                        "same-origin",
                    ),
                    (
                        header::HeaderName::from_static("cross-origin-embedder-policy"),
                        "require-corp",
                    ),
                    (header::CACHE_CONTROL, "no-cache"),
                    (header::VARY, "Accept-Encoding"),
                ],
                compressed.unwrap_or(bytes),
            )
                .into_response();
            if encoded {
                response
                    .headers_mut()
                    .insert(header::CONTENT_ENCODING, "gzip".parse().unwrap());
            }
            response
        }))
    }

    pub async fn run() -> std::io::Result<()> {
        let address = std::env::var("DRAWPILE_ADDR").unwrap_or_else(|_| "127.0.0.1:8080".into());
        // Both workspace and package launches must see the same existing rooms.
        // A standalone installation keeps dist/ and data/ in the working directory.
        let package = std::path::Path::new("src/web");
        let root = if package.join("Cargo.toml").is_file() {
            package
        } else {
            std::path::Path::new(".")
        };
        let dist = root.join("dist");
        let path = std::env::var_os("DRAWPILE_DB")
            .map(std::path::PathBuf::from)
            .unwrap_or_else(|| root.join("data/rooms.redb"));
        let app = Router::new()
            .route("/", asset(&dist, "index.html", "text/html; charset=utf-8")?)
            .route(
                "/drawpile.js",
                asset(&dist, "drawpile.js", "text/javascript")?,
            )
            .route(
                "/export-worker.js",
                asset(&dist, "export-worker.js", "text/javascript")?,
            )
            .route(
                "/drawpile_bg.wasm",
                asset(&dist, "drawpile_bg.wasm", "application/wasm")?,
            )
            .route("/ws/{room}", get(upgrade))
            .with_state(Server {
                rooms: Rooms::default(),
                db: store::open(&path)?,
                snapshots: snapshots::Budget {
                    workers: Arc::new(Semaphore::new(2)),
                    memory: Arc::new(Semaphore::new(128)),
                },
            });
        let listener = tokio::net::TcpListener::bind(address).await?;
        println!("http://{}", listener.local_addr()?);
        axum::serve(listener, app).await
    }
}

#[cfg(not(target_arch = "wasm32"))]
#[tokio::main]
async fn main() -> std::io::Result<()> {
    server::run().await
}
