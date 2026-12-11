#!/usr/bin/env python3
"""Local synthetic gateway integration tests. Run from the course repository."""
import argparse
import contextlib
from datetime import datetime, timezone
from pathlib import Path
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import json

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from lab_peer import encode, decode, send, receive, Server
from init_database import initialize
import socketserver


def merchant(n):
    return f'MERCHANT{n:07d}'


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


class Authorizer(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        while True:
            try:
                payload = receive(self.request)
                mti, fields = decode(payload)
                with self.server.lock:
                    self.server.received.append((mti, dict(fields), payload))
                reply = {de: fields[de] for de in (11, 13, 37) if de in fields}
                reply[39] = '00'
                send(self.request, encode(mti[:2] + str(int(mti[2])+1) + mti[3:], reply))
            except (EOFError, OSError, ValueError):
                return


class Suite:
    def __init__(self, db, port, peer, mode):
        self.db, self.port, self.peer, self.mode = db, port, peer, mode
        self.results = []
        self.counter = 0

    def sql(self, statement, params=()):
        with contextlib.closing(sqlite3.connect(self.db, timeout=5)) as conn:
            conn.execute('PRAGMA foreign_keys=ON')
            cur = conn.execute(statement, params)
            rows = cur.fetchall()
            conn.commit()
            return rows
    
    def database_integrity(self, initial_permissions):

        final_permissions = self.sql(
            "SELECT merchant_ref, transaction_type "
            "FROM merchant_permissions ORDER BY 1, 2"
        )

        errors = []

        # Verify that all original permissions were restored
        if initial_permissions != final_permissions:
            errors.append(
                "Initial and final permissions do not match"
            )

        # Verify SQLite database integrity
        integrity = self.sql("PRAGMA integrity_check")

        if integrity != [("ok",)]:
            errors.append(
                f"SQLite integrity check failed: {integrity}"
            )

        # Verify foreign key relationships
        foreign_keys = self.sql("PRAGMA foreign_key_check")

        if foreign_keys:
            errors.append(
                f"Foreign key violations: {foreign_keys}"
            )

        result = {
            "name": "DB01 Database integrity",
            "initial_permissions": len(initial_permissions),
            "final_permissions": len(final_permissions),
            "permissions_preserved": (
                initial_permissions == final_permissions
            ),
            "integrity_check": integrity,
            "foreign_key_check": foreign_keys,
            "errors": errors,
            "status": "FAIL" if errors else "PASS"
        }

        self.results.append(result)

        print(
            f"{result['status']} {result['name']}",
            flush=True
        )

        for error in errors:
            print(f"  {error}", flush=True)

    def historical_persistence(self):

        query = (
            "SELECT * FROM transactions ORDER BY id"
        )

        before = self.sql(query)

        # Generate a new allowed transaction
        self.case("HP01 New transaction persistence")

        after = self.sql(query)

        errors = []

        # Existing records must remain unchanged
        after_by_id = {
            row[0]: row for row in after
        }

        for row in before:

            if row[0] not in after_by_id:
                errors.append(
                    f"Historical record deleted: {row[0]}"
                )

            elif after_by_id[row[0]] != row:
                errors.append(
                    f"Historical record modified: {row[0]}"
                )

        if len(after) <= len(before):
            errors.append(
                "No new transaction record was created"
            )

        result = {
            "name": "HP02 Historical record preservation",
            "records_before": len(before),
            "records_after": len(after),
            "errors": errors,
            "status": "FAIL" if errors else "PASS"
        }

        self.results.append(result)

        print(
            f"{result['status']} {result['name']}",
            flush=True
        )

        for error in errors:
            print(f"  {error}", flush=True)

    def permission_matrix(self):

        transaction_types = [
            ("0200", "000000", "Purchase"),
            ("0200", "4F0000", "Additional data"),
            ("0200", "200000", "Refund"),
            ("0100", "600000", "Preauthorization"),
            ("0100", "310000", "Balance inquiry")
        ]

        expected_permissions = {
            "020000": set(range(1, 11)),
            "02004F": {1, 2},
            "020020": {1},
            "010060": {4},
            "010031": set()
        }

        test_id = 0

        for number in range(1, 11):

            for mti, de3, description in transaction_types:

                test_id += 1

                transaction_type = mti + de3[:2]

                allowed = (
                    number in expected_permissions[transaction_type]
                )

                self.case(
                    name=(
                        f"MT{test_id:02d} "
                        f"Merchant {number} - {description}"
                    ),
                    mti=mti,
                    de3=de3,
                    number=number,
                    code="00" if allowed else "58",
                    forward=allowed
                )

    def case(self, name, mti='0200', de3='000000', number=1, code='00',
             forward=True, amount=500, pan='4111111111111111', omit=None):
        self.counter += 1
        stan = f'{self.counter:06d}'
        rrn = f'{self.counter:012d}'
        fields = {11: stan, 13: datetime.now(timezone.utc).strftime('%m%d'), 37: rrn}
        if mti != '0800':
            fields.update({2: pan, 3: de3, 4: f'{amount:012d}', 42: merchant(number), 49: '566'})
        if omit is not None:
            fields.pop(omit, None)
        result = dict(name=name, mti=mti, de3=de3, merchant=merchant(number), stan=stan,
                      rrn=rrn, expected_code=code, expected_forward=forward)
        errors = []
        try:
            payload = encode(mti, fields)
            with socket.create_connection(('127.0.0.1', self.port), timeout=5) as sock:
                send(sock, payload)
                response_mti, reply = decode(receive(sock))
            result.update(response_mti=response_mti, actual_code=reply.get(39),
                          response_stan=reply.get(11), response_rrn=reply.get(37))
            expected_mti = mti[:2] + str(int(mti[2])+1) + mti[3:]
            for actual, expected, label in [(response_mti, expected_mti, 'MTI'),
                (reply.get(39), code, 'DE39'), (reply.get(11), stan, 'STAN'),
                (reply.get(37), rrn, 'RRN')]:
                if actual != expected:
                    errors.append(f'{label}: expected {expected}, got {actual}')
        except (OSError, EOFError, ValueError) as exc:
            errors.append(f'Exchange failed: {exc}')
        with self.peer.lock:
            matches = [p for _, f, p in self.peer.received if f.get(11)==stan and f.get(37)==rrn]
        result['upstream_count'] = len(matches)
        if len(matches) != int(forward):
            errors.append(f'Upstream count: expected {int(forward)}, got {len(matches)}')
        if matches and matches[0] != payload:
            errors.append('Forwarded payload changed')
        try:
            rows = self.sql('SELECT stan,rrn,merchant_ref,operation,status,outcome_code FROM transactions WHERE stan=? AND rrn=?', (stan,rrn))
            result['database_rows'] = rows
            if mti in ('0100','0200') and omit is None:
                if not rows:
                    errors.append('No persisted transaction')
                elif not any(row[-1] == code for row in rows):
                    errors.append('Expected outcome not found in persistence')
        except sqlite3.Error as exc:
            errors.append(f'Persistence query failed: {exc}')
        result['errors'] = errors
        result['status'] = 'FAIL' if errors else 'PASS'
        self.results.append(result)
        print(f"{result['status']} {name} STAN={stan} expected={code} actual={result.get('actual_code','-')} upstream={len(matches)}", flush=True)
        for error in errors:
            print('  ' + error, flush=True)

    def regression(self):
        self.case('RT01 valid purchase')
        self.case('RT02 unregistered merchant', number=9999, code='03', forward=False)
        self.case('RT03 invalid Luhn', pan='4111111111111112', code='14', forward=False)
        self.case('RT04 below amount limit', amount=999999)
        self.case('RT05 at amount limit', amount=1000000, code='61', forward=False)
        self.case('RT06 above amount limit', amount=1000001, code='61', forward=False)
        self.case('RT07 missing DE2', omit=2, code='30', forward=False)
        # These use the supplied lab profile, not a complete network specification.
        self.case('RT08 financial advice', mti='0220')
        self.case('RT09 reversal', mti='0420')
        self.case('RT10 network management', mti='0800')

    def permissions(self):
        cases = [('purchase first merchant','0200','000000',1,True),
                 ('purchase last merchant','0200','000000',10,True),
                 ('additional data merchant 1','0200','4F0000',1,True),
                 ('additional data merchant 2','0200','4F0000',2,True),
                 ('additional data denied','0200','4F0000',3,False),
                 ('refund allowed','0200','200000',1,True),
                 ('refund denied','0200','200000',2,False),
                 ('preauthorization allowed','0100','600000',4,True),
                 ('preauthorization denied','0100','600000',3,False),
                 ('balance inquiry denied','0100','310000',1,False)]
        for i,(name,mti,de3,n,allowed) in enumerate(cases,1):
            self.case(f'FT{i:02d} {name}',mti,de3,n,'00' if allowed else '58',allowed)

    def dynamic(self):
        # Administrative changes apply only to the disposable test database.
        key = (merchant(1),'020000')
        self.case('DP01 existing permission')
        self.sql('DELETE FROM merchant_permissions WHERE merchant_ref=? AND transaction_type=?',key)
        try:
            self.case('DP02 removed permission',code='58',forward=False)
        finally:
            self.sql('INSERT INTO merchant_permissions VALUES (?,?)',key)
        self.case('DP03 restored permission')
        key = (merchant(2),'020020')
        self.sql('INSERT INTO merchant_permissions VALUES (?,?)',key)
        try:
            self.case('DP04 new permission',de3='200000',number=2)
        finally:
            self.sql('DELETE FROM merchant_permissions WHERE merchant_ref=? AND transaction_type=?',key)
        self.case('DP05 removed new permission',de3='200000',number=2,code='58',forward=False)


    def technical_errors(self):

        # ET01: Empty permission table
        permissions = self.sql(
            "SELECT merchant_ref, transaction_type "
            "FROM merchant_permissions"
        )

        self.sql("DELETE FROM merchant_permissions")

        try:
            self.case(
                "ET01 Empty permission table",
                code="58",
                forward=False
            )
        finally:
            for permission in permissions:
                self.sql(
                    "INSERT INTO merchant_permissions "
                    "VALUES (?, ?)",
                    permission
                )

        # ET02: Permission lookup failure
        self.sql(
            "ALTER TABLE merchant_permissions "
            "RENAME TO merchant_permissions_backup"
        )

        try:
            self.case(
                "ET02 Permission database error",
                code="96",
                forward=False
            )
        finally:
            self.sql(
                "ALTER TABLE merchant_permissions_backup "
                "RENAME TO merchant_permissions"
            )

        # ET03: Merchant registration lookup failure
        self.sql(
            "ALTER TABLE authorized_merchants "
            "RENAME TO authorized_merchants_backup"
        )

        try:
            self.case(
                "ET03 Merchant registration database error",
                code="96",
                forward=False
            )
        finally:
            self.sql(
                "ALTER TABLE authorized_merchants_backup "
                "RENAME TO authorized_merchants"
            )

        # ET04: Merchant registration validation priority
        self.case(
            "ET04 Unregistered merchant without permissions",
            number=9999,
            de3="200000",
            code="03",
            forward=False
        )

        # ET05: Gateway recovery after database errors
        self.case(
            "ET05 Recovery after database errors",
            code="00",
            forward=True
        )

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--gateway',required=True,type=Path)
    p.add_argument('--mode',choices=['baseline','full'],default='full')
    p.add_argument('--evidence',type=Path,default=Path('evidence'))
    args = p.parse_args()
    gateway = args.gateway.resolve()
    if not gateway.is_file():
        p.error(f'Gateway not found: {gateway}')
    out = args.evidence.resolve() / args.mode
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='gateway-tests-') as tmp:
        db = Path(tmp)/'test.sqlite'
        initialize(db)
        with Server(('127.0.0.1',0),Authorizer) as peer:
            peer.lock = threading.Lock()
            peer.received = []
            worker = threading.Thread(target=peer.serve_forever,daemon=True)
            worker.start()
            port = free_port()
            suite = Suite(db,port,peer,args.mode)
            initial = suite.sql('SELECT * FROM merchant_permissions ORDER BY 1,2')
            with (out/'gateway.log').open('w') as log:
                proc = subprocess.Popen([str(gateway),f'127.0.0.1:{port}',f'127.0.0.1:{peer.server_address[1]}'],
                    cwd=ROOT,env=dict(os.environ,ISO8583_DB_PATH=str(db)),stdout=log,stderr=subprocess.STDOUT)
                try:
                    for _ in range(100):
                        if proc.poll() is not None:
                            raise RuntimeError('Gateway exited; see gateway.log')
                        try:
                            with socket.create_connection(('127.0.0.1',port),timeout=.1):
                                break
                        except OSError:
                            time.sleep(.05)
                    else:
                        raise RuntimeError('Gateway startup timeout')
                    suite.regression()
                    if args.mode == 'full':

                        suite.permissions()
                        suite.dynamic()

                        # Additional test coverage
                        suite.technical_errors()
                        suite.permission_matrix()
                        suite.historical_persistence()
                        suite.database_integrity(initial)
                finally:
                    proc.terminate()
                    try: proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill(); proc.wait()
                    peer.shutdown()
                    worker.join(timeout=3)
                    (out/'results.json').write_text(json.dumps(suite.results,indent=2))
                    (out/'database_results.json').write_text(json.dumps({'initial_permissions':initial,
                        'final_permissions':suite.sql('SELECT * FROM merchant_permissions ORDER BY 1,2'),
                        'transactions':suite.sql('SELECT stan,rrn,merchant_ref,operation,status,outcome_code FROM transactions')},indent=2))
                    with peer.lock:
                        (out/'authorizer.log').write_text('\n'.join(f'MTI={m} DE3={f.get(3)} DE42={f.get(42)} STAN={f.get(11)} RRN={f.get(37)}' for m,f,_ in peer.received)+'\n')
            passed = sum(r['status']=='PASS' for r in suite.results)
            total = len(suite.results)
            summary = f'{args.mode}: {passed}/{total} PASS; {total-passed} FAIL'
            print(summary)
            (out/'summary.txt').write_text(summary+'\n')
            return 0 if passed==total else 1


if __name__ == '__main__':
    sys.exit(main())
