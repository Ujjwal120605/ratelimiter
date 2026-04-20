# Real-Time Rate Limiter & API Gateway (C++17 + Redis)

A production-style **C++17 API gateway** that enforces real-time rate limiting with Redis-backed state, exposes HTTP endpoints with Crow, and includes a live dashboard for traffic analytics.

This project is designed as both:
- a practical distributed systems build, and
- an interview-ready showcase of rate limiting architecture choices.

## Highlights

- **Rate limiting core in C++17** with a pluggable store abstraction
- **Redis integration (hiredis)** for fast shared state and TTL-based cleanup
- **HTTP gateway (Crow)** with `/check` and `/metrics` endpoints
- **Live dashboard (Vanilla JS + Chart.js)** for traffic and latency visibility
- **Thread-safe metrics collection** with rolling p99 latency computation
- **GoogleTest scaffold** for infra and algorithm-level testing

## Architecture

### 1) Gateway Layer (`HttpServer`)
- Accepts client requests at `/check`
- Delegates allow/deny decisions to `TokenBucket::Allow(subject_key)`
- Collects runtime metrics:
  - total requests
  - blocked requests
  - block rate %
  - p99 latency
- Exposes `/metrics` for dashboard polling

### 2) Rate Limiter Layer (`TokenBucket`)
- Handles token refill and consume operations per subject key
- Uses a storage interface (`ITokenBucketStore`) so logic is decoupled from Redis specifics
- Current concrete store: `RedisTokenBucketStore`

### 3) Data/Config Layer
- `RedisClient`: wrapper around hiredis commands with guarded parsing and error codes
- `ConfigLoader`: loads gateway tiers/rules from `config/rules.json`

### 4) Dashboard Layer (`dashboard/index.html`)
- Polls backend metrics in real time
- Visualizes request volume and p99 latency
- Includes request tester + burst tester controls

## Tech Stack

- **Language**: C++17
- **HTTP**: Crow
- **Data Store**: Redis
- **Redis Client**: hiredis
- **Build System**: CMake (3.20+)
- **Testing**: GoogleTest
- **Frontend**: HTML, CSS, Vanilla JS, Chart.js

## Project Structure

```text
ratelimiter/
├── CMakeLists.txt
├── README.md
├── install_and_run.sh
├── config/
│   └── rules.json
├── include/
│   ├── config_loader.hpp
│   ├── http_server.hpp
│   ├── redis_client.hpp
│   └── token_bucket.hpp
├── src/
│   ├── config_loader.cpp
│   ├── http_server.cpp
│   ├── main.cpp
│   ├── redis_client.cpp
│   └── token_bucket.cpp
├── dashboard/
│   └── index.html
└── tests/
    ├── test_infra_stub.cpp
    └── test_token_bucket.cpp
```

## API Endpoints

### `POST /check`
Checks whether a request is allowed for a given subject and tier.

Request:
```json
{
  "subject_key": "user_abc",
  "tier": "pro"
}
```

Success (allowed):
```json
{
  "allowed": true,
  "tokens_remaining": 42,
  "subject_key": "user_abc",
  "tier": "pro"
}
```

Success (blocked):
```json
{
  "allowed": false,
  "tokens_remaining": 0,
  "retry_after_seconds": 60,
  "subject_key": "user_abc",
  "tier": "pro"
}
```

### `GET /metrics`
Returns live gateway metrics:

```json
{
  "total_requests": 1203,
  "blocked_requests": 77,
  "block_rate_pct": 6.4,
  "latency_p99_ms": 12.76
}
```

## Local Run

### Prerequisites
- CMake 3.20+
- C++ compiler with C++17 support
- Redis server
- hiredis development package

### Run

```bash
./install_and_run.sh
```

Then open:
- Dashboard: `file:///.../dashboard/index.html`
- Backend: `http://localhost:18080`

## Configuration

Tier rules are defined in:
- `config/rules.json`

Current defaults include:
- free: 10 req/min
- pro: 100 req/min
- enterprise: 1000 req/min

## Testing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Resume Bullet (Suggested)

Built a **C++17 real-time rate limiter and API gateway** using **Redis + hiredis**, exposing low-latency HTTP checks and live traffic analytics dashboard, with thread-safe metrics and p99 latency tracking.

## Roadmap

- Sliding window limiter mode
- Leaky bucket queue mode
- Top-K violator analytics
- CIDR/IP trie blocking
- Docker Compose one-command deployment

## Author

**Ujjwal Bajpai**

