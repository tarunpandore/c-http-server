# c-http-server

A lightweight concurrent HTTP/1.1 server written in C using POSIX sockets and `pthreads`, packaged in a multi-stage Alpine Docker image.

## Features
- **Concurrent requests:** Thread-per-connection (`pthread_create` + `pthread_detach`) with `SO_RCVTIMEO` (5s) socket read timeout.
- **Endpoints & static files:** `GET /health` JSON health check, `GET`/`HEAD` static file serving from `./public` with MIME type detection.
- **Security & reliability:** Canonical path-traversal protection (`..` and `realpath` check returning `403 Forbidden`), `SO_REUSEADDR`, `SIGPIPE` ignored, graceful `SIGINT`/`SIGTERM` shutdown, and non-root Docker user (`uid 10001`).
- **Observability:** UTC structured access logs to `stdout` (`timestamp method path status bytes`).

## Build & Run

### Docker (recommended on Windows/macOS/Linux)
```sh
docker build -t c-http-server:1.0 .
docker run -d --name c-http-server -p 8080:8080 c-http-server:1.0
```

### Native Linux / WSL2
```sh
make
./server 8080
```

## Verify
```sh
sh tests/smoke.sh http://127.0.0.1:8080
```

Verified checks:
- `GET /health` → `200 OK`
- `GET /` → `200 OK`
- `HEAD /` → `200 OK`
- `GET /does-not-exist` → `404 Not Found`
- `GET /../etc/passwd` → `403 Forbidden`
- `POST /` → `405 Method Not Allowed`
- 10 concurrent `/health` requests → all `200 OK`

## Image Size
- Multi-stage `alpine:3.20` image (`c-http-server:1.0`): **12.2 MB** disk usage (**3.64 MB** content size).
