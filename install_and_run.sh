#!/usr/bin/env bash
set -euo pipefail

echo "──────────────────────────────────────"
echo " Step 1: Detect operating system"
echo "──────────────────────────────────────"
OS_NAME="$(uname -s)"
case "${OS_NAME}" in
  Linux|Darwin)
    ;;
  *)
    echo "Unsupported OS"
    exit 1
    ;;
esac

echo "──────────────────────────────────────"
echo " Step 2: Install cmake if missing"
echo "──────────────────────────────────────"
if ! command -v cmake >/dev/null 2>&1; then
  if [[ "${OS_NAME}" == "Linux" ]]; then
    sudo apt-get update
    sudo apt-get install -y cmake
  else
    brew install cmake
  fi
fi

echo "──────────────────────────────────────"
echo " Step 3: Install redis if missing"
echo "──────────────────────────────────────"
if ! command -v redis-server >/dev/null 2>&1; then
  if [[ "${OS_NAME}" == "Linux" ]]; then
    sudo apt-get install -y redis-server
  else
    brew install redis
  fi
fi

echo "──────────────────────────────────────"
echo " Step 4: Install hiredis if missing"
echo "──────────────────────────────────────"
if ! pkg-config --exists hiredis; then
  if [[ "${OS_NAME}" == "Linux" ]]; then
    sudo apt-get install -y libhiredis-dev
  else
    brew install hiredis
  fi
fi

echo "──────────────────────────────────────"
echo " Step 5: Ensure redis-server is running"
echo "──────────────────────────────────────"
if ! redis-cli ping 2>/dev/null | rg -q "^PONG$"; then
  if [[ "${OS_NAME}" == "Linux" ]]; then
    if ! sudo service redis-server start; then
      redis-server --daemonize yes
    fi
  else
    if ! brew services start redis; then
      redis-server --daemonize yes
    fi
  fi
fi
echo "[REDIS] Redis is running."

echo "──────────────────────────────────────"
echo " Step 6: Configure and build gateway"
echo "──────────────────────────────────────"
mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j"$(nproc 2>/dev/null || sysctl -n hw.logicalcpu)"
cd ..

echo "──────────────────────────────────────"
echo " Step 7: Run ratelimiter gateway"
echo "──────────────────────────────────────"
./build/ratelimiter_gateway \
  --port 18080 \
  --config config/rules.json \
  --redis-host 127.0.0.1 \
  --redis-port 6379
