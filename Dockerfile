# Multi-stage build for the DSA Network Failure & Routing Engine.
#
# Stage 1 compiles the C++ engine on Linux, builds the test suite, and RUNS the
# tests so a broken build fails the image build instead of shipping.
# Stage 2 copies only the static binary + web assets into the final image.

# syntax=docker/dockerfile:1
FROM debian:bookworm-slim AS builder

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential \
        ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY engine engine
COPY tests tests
COPY web web

# Static build keeps the binary self-contained so the runtime stage does not
# need any extra libraries installed.
RUN mkdir -p /out \
    && g++ -std=c++17 -O2 -static -Iengine -pthread \
        engine/main.cpp engine/engine.cpp engine/algorithms.cpp \
        -o /out/engine \
    && g++ -std=c++17 -O2 -static -Iengine -pthread \
        tests/tests.cpp engine/engine.cpp engine/algorithms.cpp \
        -o /out/tests \
    && /out/tests

FROM debian:bookworm-slim AS runtime

ENV PORT=8080
EXPOSE 8080

WORKDIR /app
COPY --from=builder /out/engine /app/engine
COPY --from=builder /src/web /app/web

# Render injects the $PORT env var; the engine reads it and falls back to 8080.
# It also listens on 0.0.0.0 (INADDR_ANY) so the service is reachable from
# outside the container.
CMD ["/app/engine", "--root", "/app"]