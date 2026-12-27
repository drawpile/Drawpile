// SPDX-License-Identifier: GPL-3.0-or-later
//! Keep one immutable representation per asset. Browsers reuse validated
//! bytes across rooms. Never put room contents or participant keys here.
use super::{
    Bytes, Digest, HeaderMap, IntoResponse, Response, Server, Sha256, StatusCode, get, header,
};
use axum::body::Body;
use flate2::read::GzDecoder;
use std::{
    io::{self, Read},
    path::Path,
    sync::Arc,
};

pub(super) fn asset(
    dist: &Path,
    name: &str,
    mime: &'static str,
) -> io::Result<axum::routing::MethodRouter<Server>> {
    let compressed = name != "index.html";
    let path = if compressed {
        dist.join(format!("{name}.gz"))
    } else {
        dist.join(name)
    };
    let file = Arc::new(Asset::new(std::fs::read(path)?.into(), compressed, mime));
    Ok(get(move |headers: HeaderMap| async move {
        file.respond(&headers)
    }))
}

struct Asset {
    bytes: Bytes,
    compressed: bool,
    mime: &'static str,
    tags: [String; 2],
}

impl Asset {
    fn new(bytes: Bytes, compressed: bool, mime: &'static str) -> Self {
        let hash = format!("{:x}", Bytes::copy_from_slice(&Sha256::digest(&bytes)));
        Self {
            bytes,
            compressed,
            mime,
            tags: [format!(r#""identity-{hash}""#), format!(r#""gzip-{hash}""#)],
        }
    }

    fn respond(&self, request: &HeaderMap) -> Response {
        let gzip = self.compressed && accepts_gzip(request);
        let tag = self.tags[usize::from(gzip)].as_str();
        let fresh = request
            .get_all(header::IF_NONE_MATCH)
            .iter()
            .filter_map(|v| v.to_str().ok())
            .flat_map(|v| v.split(','))
            .map(str::trim)
            .any(|v| v == "*" || v.strip_prefix("W/").unwrap_or(v) == tag);
        let (status, body) = if fresh {
            (StatusCode::NOT_MODIFIED, Body::empty())
        } else if gzip || !self.compressed {
            (StatusCode::OK, Body::from(self.bytes.clone()))
        } else {
            // Non-gzip clients get a backpressured stream from the same
            // build. No second resident WASM image or per-request full copy.
            let decoder = GzDecoder::new(io::Cursor::new(self.bytes.clone()));
            let chunks = futures_util::stream::try_unfold(decoder, |mut decoder| async move {
                tokio::task::yield_now().await;
                let mut buf = vec![0; 64 * 1024];
                let n = decoder.read(&mut buf)?;
                buf.truncate(n);
                Ok::<_, io::Error>((n != 0).then_some((buf, decoder)))
            });
            (StatusCode::OK, Body::from_stream(chunks))
        };
        let mut response = (
            status,
            [
                (header::CONTENT_TYPE, self.mime),
                (
                    header::HeaderName::from_static("cross-origin-opener-policy"),
                    "same-origin",
                ),
                (
                    header::HeaderName::from_static("cross-origin-embedder-policy"),
                    "require-corp",
                ),
                (header::CACHE_CONTROL, "no-cache"),
                (header::ETAG, tag),
                (header::VARY, "Accept-Encoding"),
            ],
            body,
        )
            .into_response();
        if gzip {
            response
                .headers_mut()
                .insert(header::CONTENT_ENCODING, "gzip".parse().unwrap());
        }
        response
    }
}

fn accepts_gzip(headers: &HeaderMap) -> bool {
    let mut wildcard = false;
    for token in headers
        .get_all(header::ACCEPT_ENCODING)
        .iter()
        .filter_map(|v| v.to_str().ok())
        .flat_map(|v| v.split(','))
    {
        let mut parts = token.split(';').map(str::trim);
        let coding = parts.next().unwrap();
        let allowed = parts.all(|param| {
            param.split_once('=').is_some_and(|(k, v)| {
                k.trim().eq_ignore_ascii_case("q")
                    && v.trim().parse::<f32>().is_ok_and(|q| q > 0. && q <= 1.)
            })
        });
        if coding.eq_ignore_ascii_case("gzip") {
            return allowed;
        }
        if coding == "*" {
            wildcard = allowed;
        }
    }
    wildcard
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::to_bytes;
    use std::io::Write;

    #[tokio::test]
    async fn revalidate_the_chosen_representation_without_resending_wasm() {
        let raw = vec![42u8; 160_000];
        let mut encoder = flate2::write::GzEncoder::new(Vec::new(), flate2::Compression::fast());
        encoder.write_all(&raw).unwrap();
        let gz = Bytes::from(encoder.finish().unwrap());
        let file = Asset::new(gz.clone(), true, "application/wasm");
        let mut headers = HeaderMap::new();
        headers.insert(header::ACCEPT_ENCODING, "br, GZip;q=0.9".parse().unwrap());
        let first = file.respond(&headers);
        assert_eq!(first.status(), StatusCode::OK);
        assert_eq!(first.headers()[header::CONTENT_ENCODING], "gzip");
        let tag = first.headers()[header::ETAG].to_str().unwrap().to_owned();
        assert_eq!(to_bytes(first.into_body(), raw.len()).await.unwrap(), gz);
        headers.insert(
            header::IF_NONE_MATCH,
            format!("\"old\", W/{tag}").parse().unwrap(),
        );
        let cached = file.respond(&headers);
        assert_eq!(cached.status(), StatusCode::NOT_MODIFIED);
        assert_eq!(cached.headers()[header::VARY], "Accept-Encoding");
        assert_eq!(
            cached.headers()["cross-origin-embedder-policy"],
            "require-corp"
        );
        assert!(to_bytes(cached.into_body(), 0).await.unwrap().is_empty());
        headers.insert(header::ACCEPT_ENCODING, "*, gzip;q=0".parse().unwrap());
        let plain = file.respond(&headers);
        assert_ne!(plain.headers()[header::ETAG], tag);
        assert_eq!(plain.status(), StatusCode::OK);
        assert!(!plain.headers().contains_key(header::CONTENT_ENCODING));
        assert_eq!(to_bytes(plain.into_body(), raw.len()).await.unwrap(), raw);
    }
}
