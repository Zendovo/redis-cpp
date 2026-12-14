# Build Your Own Redis in C++

This Linux server implements a subset of Redis as part of the [CodeCrafters Redis challenge](https://codecrafters.io/challenges/redis). It uses a single `epoll` loop for client sockets and replica streams.

## Build and run

Build with CMake and a C++23 compiler on Linux.

```sh
cmake -S . -B build
cmake --build build
./build/server --port 6379
```

## Implementation Details

### Server

One Linux `epoll` loop handles client commands, replica connections, and `WAIT` deadlines. Each socket keeps its own input and output buffers. The RESP parser extracts complete commands from pipelined or fragmented input, and the server resumes partial sends from the byte where they stopped.

### CommandHandler

`CommandHandler` owns the in-memory store, key expiration deadlines, and persistence. The event loop orders writes with reads and replication. With AOF enabled, it batches validated writes and applies them after the log is synced.

### CommandRegistry

`CommandRegistry` registers commands such as `PING`, `GET`, and `INFO` by name. The server handles commands that need connection state, including `PSYNC` and `WAIT`, in the event loop.

### RDB Parser

`RdbParser` reads and writes string snapshots, including binary keys and values and absolute expiration times. It reads snapshots produced by the project's older RDB writer. Startup recovery and full replication sync use the same snapshot format.

### Config

`Config` maps command-line flags to startup settings for the listener, persistence files, and replica connections. `CONFIG GET` exposes the persistence paths and replication backlog size. `INFO replication` reports the role, byte offset, and replica count or upstream link state.

## Persistence

Set `--dir` and `--dbfilename` to load an RDB snapshot on startup and write one on graceful shutdown. Add `--appendonly yes` to enable AOF. The default filename is `appendonly.aof` under `--dir`. Override it with `--appendfilename`.

```sh
./build/server --port 6379 --dir /tmp/redis-master --dbfilename dump.rdb --appendonly yes
```

Create the data directory before starting the server. If the AOF already exists, the server rebuilds the database from it. On first use, the server loads the configured RDB and seeds the new log with that data. AOF group commit collects `SET` records from client writes and the upstream replication stream during an event-loop pass. A pipeline or several ready clients can share one file write and `fsync`. The server applies the batch, replicates it, and replies only after the sync succeeds. Commands that depend on the pending writes, including `GET`, `WAIT`, and `PSYNC`, flush the batch first. A single sequential writer still incurs one sync per write. The log records expiration deadlines as `PXAT` so restarting the server preserves the original expiry time. Replay discards an incomplete final record after a crash. The AOF grows with each write. This implementation has no background rewrite.

## Replication

Run each replica with its own data directory if it uses persistence.

```sh
./build/server --port 6380 --replicaof 127.0.0.1 6379
./build/server --port 6381 --replicaof 127.0.0.1 6379
```

1. The replica connects to the master and sends `PING`, `REPLCONF listening-port`, `REPLCONF capa psync2`, and `PSYNC ? -1`. The master takes an RDB snapshot of its live dataset and queues `+FULLRESYNC <id> <offset>` followed by the length-prefixed RDB bytes. The replica replaces its local dataset with the snapshot. With AOF enabled, it also replaces its log with records that rebuild that snapshot.
2. The master keeps the handshake socket open for each replica. After the snapshot, it queues every successful `SET` on all replica sockets in the same order. Each connection has its own output buffer, so a partial socket write resumes at the correct position. Expiring writes carry the master's absolute deadline to each replica.
3. The master advances the replication offset by the number of wire bytes it adds to the stream. The replica starts at the offset in `FULLRESYNC` and advances only after consuming each complete command. Snapshot and handshake bytes are outside that count. On `REPLCONF GETACK *`, the replica sends `REPLCONF ACK <offset>` for the bytes processed before that request, then counts the GETACK frame itself.
4. On the same client connection as the writes, issue `WAIT 2 1000` to wait up to 1,000 milliseconds for two replicas. The master uses the offset of that client's last successful write and counts distinct connected replicas whose ACK covers it. If the count is already sufficient, it returns immediately. Otherwise it sends `REPLCONF GETACK *`, pauses that client's command processing, and keeps serving other sockets. It returns the number of qualifying replicas when the requested count is met or the timer expires. A timeout of `0` waits indefinitely. `WAIT` confirms replication progress.

`SET` and `WAIT` can produce small replies on separate passes through the event loop. The server enables `TCP_NODELAY` on client and replication sockets so a ready reply or replication message can be sent while earlier bytes are awaiting a TCP acknowledgment. The output buffer still combines frames that are ready together. The master uses `REPLCONF ACK` to track replica progress.

### Reconnecting a replica

A replica retries a dropped connection automatically. During reconnect it can serve the dataset from its last successful sync. Before the first sync, `GET` and `KEYS` return `LOADING`. The current link state is available through `INFO replication`.

The master retains up to 1 MiB of complete replication frames by default. Change this at startup with `--repl-backlog-size <bytes>`. On reconnect, the replica sends `PSYNC <id> <next-byte-offset>`. If the replication ID is current and the first missing frame is still in the backlog, the master sends `+CONTINUE` and replays just the missing frames before live writes. If the ID changed or the offset has aged out, the master sends a fresh RDB snapshot. Resume offsets live in memory, so restarting the replica starts with full sync.

## Integration tests

```sh
python3 tests/integration.py build/server
```

The integration suite covers binary values, legacy RDB loading, AOF restart and torn-record recovery, replica reconnect and full-sync fallback, and `WAIT` with six connected replicas. Separate interoperability tests with Redis 7.0.15 passed for full sync, live writes, and `WAIT` in both directions. A forced disconnect also verified that the C++ replica resumed from a Redis master with a partial sync.

## Benchmarks

These measurements used CMake release builds, one client on loopback, and ARM64 Linux in Docker. Write tests used 64-byte values. Throughput and p99 figures are the medians of three runs.

### AOF group commit

Each run sent 4,096 `SET`s in batches of 64 and waited for all 64 replies before sending the next batch. The baseline was a temporary control build of the same C++ server forced to sync each write individually.

| AOF mode | Writes/s | p99 per batch |
| --- | ---: | ---: |
| Per-write `fsync` control | 5,933 | 12.93 ms |
| Group commit | 211,356 | 532 µs |

Group commit reached about 36× the throughput of the per-write control in this workload. In a separate syscall trace, one data `fsync` covered a pipeline of 64 writes.

### Partial resync

The dataset started with 256 values of 32 KiB each. A replica then missed 100 `SET`s with 64-byte values. The same C++ master served both a full RDB snapshot and a partial replay. Transfer time covers the `PSYNC` request through receipt of the payload and excludes reconnect delay and replica apply time. Times are medians of seven runs.

| Sync mode | Payload bytes | Median transfer time |
| --- | ---: | ---: |
| Full RDB snapshot | 8,401,804 | 2.75 ms |
| Partial replay | 10,100 | 0.16 ms |

### `WAIT 2` latency

The baseline was the C++ server before the `TCP_NODELAY` fix. Each run sent 100 `SET` and `WAIT 2 5000` pairs to a master with two replicas and waited for both replies before starting the next pair.

| Request pattern | p99 before | p99 with `TCP_NODELAY` |
| --- | ---: | ---: |
| Pipelined `SET` and `WAIT` | 46.2 ms | 294 µs |
| Separate `SET` and `WAIT` requests | 46.1 ms | 430 µs |

### Stock Redis comparison

This head-to-head used stock Redis 7.0.15 and the C++ server **before the `TCP_NODELAY` fix**. Redis used `appendfsync always` for the AOF workloads. Sequential workloads used 3,000 writes per run, the AOF pipeline used 4,096 writes per run, and `WAIT` used 100 pipelined `SET` and `WAIT 2 5000` pairs per run.

| Workload | C++ writes/s | Redis writes/s | C++ p99 | Redis p99 |
| --- | ---: | ---: | ---: | ---: |
| In-memory `SET` | 40,438 | 39,122 | 32 µs | 33 µs |
| AOF, sequential | 3,844 | 3,915 | 484 µs | 473 µs |
| AOF, pipeline of 64 | 165,637 | 179,070 | 1.37 ms | 828 µs |
| Two replicas, asynchronous | 36,637 | 24,718 | 36 µs | 47 µs |
| Two replicas, `WAIT 2` | 24 | 9,208 | 46.0 ms | 184 µs |

The pipeline p99 measures a full batch. The `WAIT` p99 measures a write and its confirmation together.
