# c-http-server

A lightweight concurrent HTTP/1.1 server written in C using POSIX sockets and `pthreads`, packaged in a multi-stage Alpine Docker image.

## Why I Built This (The Problem)

High-level web frameworks like Express or Next.js hide what happens between the operating system and a browser. When troubleshooting production issues—`Address already in use`, dropped connections, hung worker threads, `502 Bad Gateway`, or path-handling bugs—you need to understand raw TCP sockets, HTTP/1.1 framing, file descriptors, and OS signals.

I built this server from scratch in C to practice systems-level networking, Linux process/signal behavior, and container packaging without relying on any HTTP libraries.

## What I Did

- **POSIX Socket Server ([`src/server.c`](src/server.c)):** Implemented the full TCP lifecycle (`socket` → `bind` → `listen` → `accept`) on IPv4 with `SO_REUSEADDR` for clean restarts and `SO_RCVTIMEO` (5s) so stalled clients cannot tie up threads indefinitely.
- **Concurrency & Signals:** Handled concurrent connections with detached `pthreads`, ignored `SIGPIPE` so mid-transfer client disconnects do not terminate the process, and added `SIGINT`/`SIGTERM` handlers for graceful shutdown.
- **HTTP/1.1 Routing & Security:**
  - Supports `GET` and `HEAD` (`405 Method Not Allowed` for other methods, `400 Bad Request` for malformed requests).
  - Exposes `GET /health` returning `{"status":"ok"}` (`200 OK`, `application/json`).
  - Serves static files from `./public` with MIME type detection and canonical `realpath()` path-traversal checks (`403 Forbidden` on `..` or escapes outside the document root).
  - Emits UTC structured access logs (`timestamp method path status bytes`) flushed immediately to `stdout`.
- **Containerization & CI ([`Dockerfile`](Dockerfile), [`Makefile`](Makefile), [`.github/workflows/ci.yml`](.github/workflows/ci.yml)):**
  - Compiled strictly with `-Wall -Wextra -Werror -O2 -pthread`.
  - Built a multi-stage `alpine:3.20` Docker image running as a non-root user (`uid 10001`), measuring **12.2 MB** disk usage (**3.64 MB** content size).
  - Automated endpoint, path-traversal, and 10-request concurrency checks in [`tests/smoke.sh`](tests/smoke.sh) and GitHub Actions.

## What I Learned

1. **Standard C / musl feature macros matter:** Under Alpine's `musl` libc with `-Werror`, `_POSIX_C_SOURCE 200809L` hid `realpath()`, failing the build with an implicit declaration error. Switching to `_XOPEN_SOURCE 700` fixed it cleanly across glibc and musl.
2. **HTTP `HEAD` semantics vs `curl` behavior:** A `HEAD` response includes `Content-Length` headers without a body. Testing with `curl -X HEAD` caused `curl` to wait for a body that never arrives; using `curl --head` (`-I`) matches real HTTP `HEAD` client behavior.
3. **Production process hygiene:** Ignoring `SIGPIPE`, setting `SO_REUSEADDR` and `SO_RCVTIMEO`, flushing `stdout` for container log collectors, and separating build tools (`build-base`) from the minimal runtime stage (`alpine:3.20`) are small details that prevent real operational failures.

## Build & Run

### Docker (Windows / macOS / Linux)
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

Verified results against `c-http-server:1.0`:
- `GET /health` → `200`
- `GET /` → `200`
- `HEAD /` → `200`
- `GET /does-not-exist` → `404`
- `GET /../etc/passwd` → `403`
- `POST /` → `405`
- 10 concurrent `/health` requests → all `200`
