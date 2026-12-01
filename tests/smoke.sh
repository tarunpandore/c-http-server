#!/usr/bin/env sh
set -eu

BASE_URL="${1:-http://127.0.0.1:8080}"

check_code() {
  method="$1"
  path="$2"
  expected="$3"
  if [ "$method" = "HEAD" ]; then
    code=$(curl -s --head -o /dev/null -w "%{http_code}" "${BASE_URL}${path}")
  else
    code=$(curl -s -o /dev/null -w "%{http_code}" -X "$method" "${BASE_URL}${path}")
  fi
  if [ "$code" != "$expected" ]; then
    echo "FAIL: $method $path expected $expected got $code"
    exit 1
  fi
  echo "PASS: $method $path -> $code"
}

check_code GET /health 200
check_code GET / 200
check_code HEAD / 200
check_code GET /does-not-exist 404
curl -s --path-as-is -o /dev/null -w "%{http_code}\n" "${BASE_URL}/../etc/passwd" | grep -q "^403$"
echo "PASS: GET /../etc/passwd -> 403"
check_code POST / 405

echo "Running 10 concurrent /health requests..."
for i in $(seq 1 10); do
  curl -sf "${BASE_URL}/health" >/dev/null &
done
wait
echo "PASS: 10 concurrent requests succeeded"
