#!/usr/bin/env python3
import argparse, os, socket, sqlite3, time
import test_day05_gateway as public
h = public.day4

def connect(port):
    s = socket.create_connection(('127.0.0.1', port), timeout=2)
    s.settimeout(2)
    return s

def closed(s):
    try:
        assert s.recv(1) == b'', 'unexpected response'
    except ConnectionResetError:
        pass

def malformed(binary):
    with h.gateway_env(binary, {}) as (port, db, upstream):
        for data in (b'\x00\x00', b'\x00', b'\x00\x20abc'):
            with connect(port) as s:
                s.sendall(data); s.shutdown(socket.SHUT_WR); closed(s)
        public.check_no_upstream(upstream)
        assert h.rows(db) == []

def slow_and_isolation(binary):
    req, _ = h.request()
    reject, _ = h.request(stan='100002', rrn='123456789002', amount=1000000)
    with h.gateway_env(binary, {}, hold=True) as (port, db, upstream):
        with connect(port) as slow:
            start = time.monotonic(); slow.sendall(h.framed(req))
            deadline = start + 1
            while not upstream.received and time.monotonic() < deadline: time.sleep(.01)
            assert upstream.received == [req]
            with connect(port) as bad:
                bad.sendall(b'\x00\x00'); closed(bad)
            with connect(port) as good:
                good.sendall(h.framed(reject))
                assert public.decode(h.receive(good))[1][39] == '61'
            closed(slow)
            assert time.monotonic()-start < 2
        rows = h.rows(db)
        assert len(rows)==2 and rows[0]['status']=='PENDING' and rows[1]['outcome_code']=='61', rows
        assert upstream.received == [req]

def database_fault(binary, locked=False):
    req, _ = h.request(amount=1000000 if locked else 2500)
    with h.gateway_env(binary, {}) as (port, db, upstream):
        with sqlite3.connect(db) as conn:
            if locked: conn.execute('BEGIN IMMEDIATE')
            else: conn.execute('DROP TABLE authorized_merchants'); conn.commit()
            with connect(port) as s:
                start=time.monotonic(); s.sendall(h.framed(req)); closed(s)
                assert time.monotonic()-start < 2
            conn.rollback()
        public.check_no_upstream(upstream)
        assert h.rows(db)==[]

if __name__=='__main__':
    p=argparse.ArgumentParser(); p.add_argument('--gateway',required=True); a=p.parse_args()
    os.environ['ISO8583_UPSTREAM_TIMEOUT_MS']='700'
    os.environ['ISO8583_DB_TIMEOUT_MS']='200'
    for name, fn in [('malformed_frames',malformed),('slow_upstream_and_client_isolation',slow_and_isolation),('sql_lookup_failure',database_fault),('locked_database',lambda b:database_fault(b,True))]:
        fn(a.gateway); print('PASS',name)
