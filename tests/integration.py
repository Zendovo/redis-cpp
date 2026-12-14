import pathlib
import select
import socket
import subprocess
import sys
import tempfile
import time
import unittest


SERVER = pathlib.Path(sys.argv.pop(1) if len(sys.argv) > 1 else "build/server").resolve()


def encode(*args):
    result = [f"*{len(args)}\r\n".encode()]
    for arg in args:
        if not isinstance(arg, bytes):
            arg = str(arg).encode()
        result += [f"${len(arg)}\r\n".encode(), arg, b"\r\n"]
    return b"".join(result)


class Connection:
    def __init__(self, sock):
        self.sock = sock
        self.sock.settimeout(4)
        self.input = sock.makefile("rb")

    def close(self):
        self.input.close()
        self.sock.close()

    def send(self, *args):
        self.sock.sendall(encode(*args))

    def response(self):
        line = self.input.readline()
        if not line.endswith(b"\r\n"):
            raise AssertionError(f"Incomplete response: {line!r}")
        prefix, data = line[:1], line[1:-2]
        if prefix == b":":
            return int(data)
        if prefix == b"*":
            return [self.response() for _ in range(int(data))]
        if prefix == b"$":
            length = int(data)
            if length == -1:
                return None
            body = self.input.read(length)
            if len(body) != length or self.input.read(2) != b"\r\n":
                raise AssertionError("Incomplete bulk string")
            return body
        return prefix + data

    def call(self, *args):
        self.send(*args)
        return self.response()

    def read_snapshot(self):
        length = int(self.input.readline()[1:])
        snapshot = self.input.read(length)
        if len(snapshot) != length:
            raise AssertionError("Incomplete RDB snapshot")
        return snapshot


class IntegrationTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)

    def stop(self, process, crash=False):
        if process.poll() is None:
            if crash:
                process.kill()
            else:
                process.terminate()
        return process.wait(timeout=5)

    def launch(self, *args, port=None):
        if port is None:
            with socket.socket() as reservation:
                reservation.bind(("127.0.0.1", 0))
                port = reservation.getsockname()[1]
        process = subprocess.Popen([SERVER, "--port", str(port), *map(str, args)])
        self.addCleanup(self.stop, process)
        return port, process

    def attach(self, sock):
        connection = Connection(sock)
        self.addCleanup(connection.close)
        return connection

    def connect(self, port):
        deadline = time.monotonic() + 4
        while True:
            try:
                return self.attach(socket.create_connection(("127.0.0.1", port), 0.2))
            except ConnectionRefusedError:
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.01)

    def await_value(self, client, key, expected):
        deadline = time.monotonic() + 4
        while True:
            value = client.call("GET", key)
            if value == expected:
                return
            if time.monotonic() >= deadline:
                self.assertEqual(value, expected)
            time.sleep(0.01)

    def test_aof_bootstraps_from_rdb_and_recovers_after_crash(self):
        rdb = ("--dir", self.root, "--dbfilename", "dump.rdb")
        aof = (*rdb, "--appendonly", "yes", "--appendfilename", "changes.aof")
        port, process = self.launch(*rdb)
        client = self.connect(port)
        value = bytes(range(256)) * 300
        self.assertEqual(client.call("SET", b"rdb\x00key", value), b"+OK")
        self.assertEqual(self.stop(process), 0)
        snapshot = (self.root / "dump.rdb").read_bytes()

        port, process = self.launch(*aof, port=port)
        client = self.connect(port)
        self.assertEqual(client.call("GET", b"rdb\x00key"), value)
        self.assertEqual(client.call("CONFIG", "GET", "appendonly"), [b"appendonly", b"yes"])
        self.assertEqual(client.call("SET", "recovered", "from AOF"), b"+OK")
        self.assertEqual(client.call("SET", "expired", "old"), b"+OK")
        self.assertEqual(client.call("SET", "expired", "new", "PX", 70), b"+OK")
        self.assertEqual(client.call("SET", "invalid", "no", "PX", "5x")[:4], b"-ERR")
        self.stop(process, crash=True)
        self.assertEqual((self.root / "dump.rdb").read_bytes(), snapshot)

        log = self.root / "changes.aof"
        complete = log.read_bytes()
        with log.open("ab") as file:
            file.write(encode("SET", "torn", "record")[:-3])
        time.sleep(0.09)
        port, process = self.launch(*aof, port=port)
        client = self.connect(port)
        self.assertEqual(client.call("GET", b"rdb\x00key"), value)
        self.assertEqual(client.call("GET", "recovered"), b"from AOF")
        self.assertIsNone(client.call("GET", "expired"))
        self.assertIsNone(client.call("GET", "invalid"))
        self.assertIsNone(client.call("GET", "torn"))
        self.assertEqual(log.read_bytes(), complete)
        self.assertEqual(client.call("SET", "after", "repair"), b"+OK")
        self.stop(process, crash=True)
        port, _ = self.launch(*aof, port=port)
        self.assertEqual(self.connect(port).call("GET", "after"), b"repair")

    def test_loads_and_upgrades_the_legacy_rdb_format(self):
        path = self.root / "dump.rdb"
        value = b"q" * 100
        path.write_bytes(b"REDIS0003\xfe\x00\x00\x03key" + bytes([len(value)]) + value + b"\xff")
        args = ("--dir", self.root, "--dbfilename", path.name)
        port, process = self.launch(*args)
        self.assertEqual(self.connect(port).call("GET", "key"), value)
        self.assertEqual(self.stop(process), 0)
        self.assertTrue(path.read_bytes().startswith(b"REDIS0009"))
        port, _ = self.launch(*args, port=port)
        self.assertEqual(self.connect(port).call("GET", "key"), value)

    def test_full_sync_updates_two_replicas_and_replica_aof(self):
        port, _ = self.launch()
        master = self.connect(port)
        payload = b"a\x00\xff\r\n" * 18000
        self.assertEqual(master.call("SET", "snapshot", payload), b"+OK")

        args = ("--dir", self.root, "--appendonly", "yes")
        old_port, old = self.launch(*args)
        self.assertEqual(self.connect(old_port).call("SET", "stale", "value"), b"+OK")
        self.stop(old, crash=True)

        first_port, first_process = self.launch(*args, "--replicaof", "127.0.0.1", port)
        second_port, _ = self.launch("--replicaof", f"localhost {port}")
        first, second = self.connect(first_port), self.connect(second_port)
        self.await_value(first, "snapshot", payload)
        self.await_value(second, "snapshot", payload)
        self.assertIsNone(first.call("GET", "stale"))
        self.assertTrue(first.call("SET", "local", "write").startswith(b"-READONLY"))
        self.assertEqual(master.call("SET", "live", payload[::-1]), b"+OK")
        self.assertEqual(master.call("SET", "expiry", "value", "PX", 300), b"+OK")
        self.assertEqual(master.call("WAIT", 2, 1500), 2)
        self.assertEqual(first.call("GET", "live"), payload[::-1])
        self.assertEqual(second.call("GET", "live"), payload[::-1])
        self.await_value(second, "expiry", None)

        self.stop(first_process, crash=True)
        first_port, _ = self.launch(*args, port=first_port)
        recovered = self.connect(first_port)
        self.assertEqual(recovered.call("GET", "snapshot"), payload)
        self.assertEqual(recovered.call("GET", "live"), payload[::-1])
        self.assertIsNone(recovered.call("GET", "expiry"))
        self.assertIsNone(recovered.call("GET", "stale"))

    def test_getack_counts_complete_frames_and_excludes_snapshot(self):
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen()
            listener.settimeout(4)
            port, _ = self.launch("--replicaof", "127.0.0.1", listener.getsockname()[1])
            upstream = self.attach(listener.accept()[0])

        self.assertEqual(upstream.response(), [b"PING"])
        upstream.sock.sendall(b"+PONG\r\n")
        self.assertEqual(upstream.response(), [b"REPLCONF", b"listening-port", str(port).encode()])
        upstream.sock.sendall(b"+OK\r\n")
        self.assertEqual(upstream.response(), [b"REPLCONF", b"capa", b"psync2"])
        upstream.sock.sendall(b"+OK\r\n")
        self.assertEqual(upstream.response(), [b"PSYNC", b"?", b"-1"])

        snapshot = b"REDIS0009\xff" + bytes(8)
        first_write = encode("SET", "key", b"\x00x")
        ack = encode("REPLCONF", "GETACK", "*")
        upstream.sock.sendall(b"+FULLRESYNC " + b"a" * 40 + b" 42\r\n")
        upstream.sock.sendall(f"${len(snapshot)}\r\n".encode() + snapshot + first_write[:-1])
        self.assertFalse(select.select([upstream.sock], [], [], 0.03)[0])

        upstream.sock.sendall(first_write[-1:] + ack + b"\n" + encode("PING") + ack)
        first_offset = 42 + len(first_write)
        self.assertEqual(upstream.response(), [b"REPLCONF", b"ACK", str(first_offset).encode()])
        last_offset = first_offset + len(ack) + len(encode("PING"))
        self.assertEqual(upstream.response(), [b"REPLCONF", b"ACK", str(last_offset).encode()])
        self.assertEqual(self.connect(port).call("GET", "key"), b"\x00x")

    def test_partial_sync_replays_exact_bytes_then_falls_back_after_eviction(self):
        port, _ = self.launch("--repl-backlog-size", 128)
        master = self.connect(port)
        initial = self.connect(port)
        header = initial.call("PSYNC", "?", "-1").split()
        self.assertEqual(header[0], b"+FULLRESYNC")
        self.assertTrue(initial.read_snapshot().startswith(b"REDIS"))
        _, replid, base = header
        initial.close()

        missed = encode("SET", "one", "first") + encode("SET", "two", "second")
        master.sock.sendall(missed)
        self.assertEqual(master.response(), b"+OK")
        self.assertEqual(master.response(), b"+OK")

        resumed = self.connect(port)
        self.assertEqual(resumed.call("PSYNC", replid, int(base) + 1), b"+CONTINUE")
        self.assertEqual(resumed.input.read(len(missed)), missed)
        self.assertEqual(master.call("SET", "live", "third"), b"+OK")
        self.assertEqual(resumed.response(), [b"SET", b"live", b"third"])
        resumed.close()

        self.assertEqual(master.call("SET", "large", b"x" * 150), b"+OK")
        fallback = self.connect(port)
        self.assertTrue(fallback.call("PSYNC", replid, int(base) + 1).startswith(b"+FULLRESYNC "))
        self.assertIn(b"x" * 150, fallback.read_snapshot())

        info = master.call("INFO", "replication").splitlines()
        offset = int(next(line for line in info if line.startswith(b"master_repl_offset:")).split(b":")[1])
        current = self.connect(port)
        self.assertEqual(current.call("PSYNC", replid, offset + 1), b"+CONTINUE")
        wrong_id = self.connect(port)
        self.assertTrue(wrong_id.call("PSYNC", "different-id", offset + 1).startswith(b"+FULLRESYNC "))

    def accept_upstream(self, listener, port, replid, offset):
        upstream = self.attach(listener.accept()[0])
        self.assertEqual(upstream.response(), [b"PING"])
        upstream.sock.sendall(b"+PONG\r\n")
        self.assertEqual(upstream.response(), [b"REPLCONF", b"listening-port", str(port).encode()])
        upstream.sock.sendall(b"+OK\r\n")
        self.assertEqual(upstream.response(), [b"REPLCONF", b"capa", b"psync2"])
        upstream.sock.sendall(b"+OK\r\n")
        self.assertEqual(upstream.response(), [b"PSYNC", replid, str(offset).encode()])
        return upstream

    def test_replica_reconnects_from_last_complete_frame(self):
        listener = socket.socket()
        self.addCleanup(listener.close)
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(4)
        port, _ = self.launch("--replicaof", "127.0.0.1", listener.getsockname()[1])
        client = self.connect(port)
        self.assertTrue(client.call("GET", "old").startswith(b"-LOADING"))

        snapshot = b"REDIS0009\xff" + bytes(8)
        replid = b"a" * 40
        initial = self.accept_upstream(listener, port, b"?", -1)
        first_write = encode("SET", "old", "value")
        missed = encode("SET", "next", "value")
        initial.sock.sendall(
            b"+FULLRESYNC " + replid + b" 42\r\n" + f"${len(snapshot)}\r\n".encode() +
            snapshot + first_write + missed[:12]
        )
        self.await_value(client, "old", b"value")
        initial.close()

        resumed = self.accept_upstream(listener, port, replid, 42 + len(first_write) + 1)
        self.assertIn(b"master_link_status:down", client.call("INFO", "replication"))
        self.assertEqual(client.call("GET", "old"), b"value")
        self.assertIsNone(client.call("GET", "next"))
        resumed.sock.sendall(b"+CONTINUE\r\n" + missed + encode("REPLCONF", "GETACK", "*"))
        applied_offset = 42 + len(first_write) + len(missed)
        self.assertEqual(resumed.response(), [b"REPLCONF", b"ACK", str(applied_offset).encode()])
        self.assertEqual(client.call("GET", "next"), b"value")
        self.assertIn(b"master_link_status:up", client.call("INFO", "replication"))
        resumed.close()

        received = applied_offset + len(encode("REPLCONF", "GETACK", "*"))
        full = self.accept_upstream(listener, port, replid, received + 1)
        full.sock.sendall(
            b"+FULLRESYNC " + b"b" * 40 + b" 0\r\n" + f"${len(snapshot)}\r\n".encode() +
            snapshot + encode("SET", "fresh", "value")
        )
        self.await_value(client, "fresh", b"value")
        self.assertIsNone(client.call("GET", "old"))
        self.assertIsNone(client.call("GET", "next"))

    def test_aof_batches_preserve_reply_order_and_recover_acknowledged_writes(self):
        args = ("--dir", self.root, "--appendonly", "yes")
        port, process = self.launch(*args)
        client = self.connect(port)
        writes = [encode("SET", "key", str(i)) for i in range(64)]
        client.sock.sendall(b"".join(writes) + encode("GET", "key") +
                            encode("SET", "other", "value") + b"*x\r\n")
        for _ in writes:
            self.assertEqual(client.response(), b"+OK")
        self.assertEqual(client.response(), b"63")
        self.assertEqual(client.response(), b"+OK")
        self.assertTrue(client.response().startswith(b"-ERR"))
        self.stop(process, crash=True)

        aof = self.root / "appendonly.aof"
        self.assertEqual(aof.read_bytes(), b"".join(writes) + encode("SET", "other", "value"))
        port, _ = self.launch(*args, port=port)
        recovered = self.connect(port)
        self.assertEqual(recovered.call("GET", "key"), b"63")
        self.assertEqual(recovered.call("GET", "other"), b"value")

    def test_wait_uses_distinct_replica_acks_and_the_callers_write_offset(self):
        port, _ = self.launch()
        master = self.connect(port)
        other = self.connect(port)
        replicas = [self.connect(port) for _ in range(6)]
        for replica in replicas:
            self.assertTrue(replica.call("PSYNC", "?", "-1").startswith(b"+FULLRESYNC "))
            self.assertTrue(replica.read_snapshot().startswith(b"REDIS"))

        first = encode("SET", "first", "value")
        second = encode("SET", "second", "value")
        master.sock.sendall(first[:5])
        master.sock.sendall(first[5:])
        self.assertEqual(master.response(), b"+OK")
        self.assertEqual(other.call("SET", "second", "value"), b"+OK")
        master.sock.sendall(encode("WAIT", 2, 0) + encode("PING"))
        for replica in replicas:
            self.assertEqual(replica.response(), [b"SET", b"first", b"value"])
            self.assertEqual(replica.response(), [b"SET", b"second", b"value"])
            self.assertEqual(replica.response(), [b"REPLCONF", b"GETACK", b"*"])

        self.assertEqual(other.call("PING"), b"+PONG")
        self.assertTrue(other.call("REPLCONF", "ACK", len(first)).startswith(b"-ERR"))
        replicas[0].sock.sendall(encode("REPLCONF", "ACK", len(first)) * 2)
        self.assertFalse(select.select([master.sock], [], [], 0.05)[0])
        replicas[-1].send("REPLCONF", "ACK", len(first))
        self.assertEqual(master.response(), 2)
        self.assertEqual(master.response(), b"+PONG")
        self.assertEqual(master.call("WAIT", 2, 500), 2)

        other.send("WAIT", 2, 160)
        self.assertEqual(replicas[0].response(), [b"REPLCONF", b"GETACK", b"*"])
        replicas[0].send("REPLCONF", "ACK", len(first) + len(second))
        self.assertEqual(other.response(), 1)
        replicas[0].close()
        deadline = time.monotonic() + 4
        while b"connected_slaves:5" not in other.call("INFO", "replication"):
            self.assertLess(time.monotonic(), deadline)
            time.sleep(0.01)
        self.assertEqual(other.call("WAIT", 1, 30), 0)


if __name__ == "__main__":
    unittest.main()
