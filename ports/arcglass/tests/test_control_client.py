"""Real private Unix transport fixtures; no TV, broker or credentials.

The Python parent owns a temporary socket; the C child pins its UID/PID before
sending. Send/shutdown hooks exercise precise cancellation/error boundaries
without timing races or replacing the real socket/credential operations.
"""
from pathlib import Path
import contextlib
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]


class UnixPeer:
    def __init__(self, directory, behavior='reply', mutate=None):
        self.directory = Path(directory)
        self.path = self.directory / 'control.sock'
        self.behavior = behavior
        self.mutate = mutate
        self.accepted = threading.Event()
        self.full_request = threading.Event()
        self.request_recorded = threading.Event()
        self.release = threading.Event()
        self.stopping = threading.Event()
        self.finished = threading.Event()
        self.requests = []
        self.errors = []
        self.listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            self.listener.bind(str(self.path))
            self.path.chmod(0o600)
            self.listener.listen(2)
        except BaseException:
            self.listener.close()
            raise
        self.listener.settimeout(0.1)
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        try:
            while not self.stopping.is_set():
                try:
                    connection, _ = self.listener.accept()
                except socket.timeout:
                    continue
                except OSError:
                    if not self.stopping.is_set():
                        raise
                    break
                self.accepted.set()
                with connection:
                    connection.settimeout(2)
                    data = bytearray()
                    while len(data) <= 128:
                        part = connection.recv(129 - len(data))
                        if not part:
                            break
                        data.extend(part)
                    self.requests.append(bytes(data))
                    self.request_recorded.set()
                    if len(data) != 128:
                        continue
                    self.full_request.set()
                    if self.behavior == 'withhold':
                        self.release.wait(3)
                        continue
                    reply = bytearray(data)
                    reply[:4] = b'AGR1'
                    reply[5:8] = b'\0\0\0'
                    if self.mutate:
                        reply = bytearray(self.mutate(reply))
                    if self.behavior == 'fragment':
                        for offset in range(0, len(reply), 7):
                            connection.sendall(reply[offset:offset + 7])
                    else:
                        connection.sendall(reply)
                    if self.behavior == 'hold-eof':
                        self.release.wait(3)
        except (BrokenPipeError, ConnectionResetError):
            # Full request/close failure fixtures intentionally discard replies.
            pass
        except BaseException as error:
            self.errors.append(error)
        finally:
            self.finished.set()

    def close(self):
        self.stopping.set()
        self.release.set()
        self.listener.close()
        self.thread.join(3)
        if self.thread.is_alive():
            raise AssertionError('mock Unix peer did not terminate')
        if self.errors:
            raise AssertionError(self.errors)


@unittest.skipUnless(shutil.which('cc') and sys.platform in ('darwin', 'linux'),
                     'Host C compiler and supported Unix peer credentials required')
class ControlClientTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        build = Path(cls.build.name)
        source = build / 'client-fixture.c'
        source.write_text(cls.FIXTURE.replace('@CLIENT_SOURCE@', str(ROOT / 'native/platform/control-client.c')))
        cls.binary = build / 'client-fixture'
        result = subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-I' + str(ROOT / 'native/platform'), str(source),
            str(ROOT / 'native/platform/control-message.c'), '-o', str(cls.binary)],
            capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise RuntimeError(result.stderr)

    @contextlib.contextmanager
    def endpoint(self, behavior='reply', mutate=None):
        # /tmp is a symlink on macOS; the client intentionally requires the
        # canonical path. Short paths also fit Darwin sockaddr_un.sun_path.
        with tempfile.TemporaryDirectory(prefix='ag-client-', dir='/tmp') as name:
            directory = Path(name).resolve()
            directory.chmod(0o700)
            peer = UnixPeer(directory, behavior, mutate)
            try:
                yield directory, peer
            finally:
                peer.close()

    def run_client(self, directory, mode='normal', uid=None, pid=None,
                   cancel_fd=-1, wake_fd=-1, timeout_ms=200):
        command = [str(self.binary), str(directory), mode,
                   str(os.geteuid() if uid is None else uid),
                   str(os.getpid() if pid is None else pid),
                   str(cancel_fd), str(wake_fd), str(timeout_ms)]
        descriptors = tuple(fd for fd in (cancel_fd, wake_fd) if fd >= 0)
        result = subprocess.run(command, capture_output=True, text=True,
                                pass_fds=descriptors, timeout=3)
        self.assertEqual(result.returncode, 0, result.stderr)
        value = json.loads(result.stdout)
        self.assertTrue(value['ok'], value)
        return value

    def assert_local_failure(self, value, outcome, fully_sent=False):
        self.assertEqual(value['outcome'], outcome, value)
        self.assertEqual(value['fullySent'], fully_sent, value)
        self.assertEqual(value['status'], 4 if fully_sent else 1, value)
        self.assertEqual(value['reason'], 4 if fully_sent and outcome == 3 else 3, value)

    def test_fragmented_exact_reply_preserves_identity_and_half_close(self):
        with self.endpoint('fragment') as (directory, peer):
            value = self.run_client(directory)
            self.assertEqual(value, {'ok': True, 'outcome': 0, 'fullySent': True,
                                     'status': 0, 'reason': 0, 'unchanged': False})
            self.assertTrue(peer.full_request.wait(1))
            self.assertEqual(len(peer.requests), 1)
            frame = peer.requests[0]
            self.assertEqual(frame[:8], b'AGC1\x01\0\0\0')
            self.assertEqual(frame[8:16], b'\xff' * 8)
            self.assertEqual(frame[16:24], b'\x80\0\0\0\0\0\0\x01')
            self.assertEqual(frame[24:32], bytes(range(1, 9)))
            self.assertEqual(frame[32:35], b'yt\0')

    def test_invalid_api_arguments_preserve_result_and_perform_no_connection(self):
        for mode, pid in [('bad-request', os.getpid()), ('normal', 0),
                          ('normal', 0x80000000), ('normal', os.getpid())]:
            with self.subTest(mode=mode, pid=pid), self.endpoint() as (directory, peer):
                timeout = 0 if mode == 'normal' and pid == os.getpid() else 200
                result = subprocess.run([str(self.binary), str(directory), mode,
                    str(os.geteuid()), str(pid), '-1', '-1', str(timeout)],
                    capture_output=True, text=True, timeout=3)
                self.assertEqual(result.returncode, 0, result.stderr)
                value = json.loads(result.stdout)
                self.assertFalse(value['ok'])
                self.assertTrue(value['unchanged'])
                self.assertFalse(peer.accepted.is_set())

    def test_wrong_kernel_pid_and_wrong_uid_send_no_request_bytes(self):
        for patch in [{'pid': os.getpid() + 1}, {'uid': os.geteuid() + 1}]:
            with self.subTest(patch=patch), self.endpoint() as (directory, peer):
                value = self.run_client(directory, **patch)
                # A mismatched expected UID now rejects already at the owned
                # ancestor walk. A wrong PID reaches kernel peer validation.
                self.assert_local_failure(value, 1 if 'uid' in patch else 6)
                if peer.accepted.is_set():
                    self.assertTrue(peer.request_recorded.wait(1))
                    self.assertTrue(all(not request for request in peer.requests))
                self.assertFalse(peer.full_request.is_set())

    def test_directory_and_socket_modes_must_be_exactly_private(self):
        for target, mode in [('directory', 0o750), ('directory', 0o1700),
                             ('socket', 0o666), ('socket', 0o1600)]:
            with self.subTest(target=target, mode=mode), self.endpoint() as (directory, peer):
                (directory if target == 'directory' else peer.path).chmod(mode)
                value = self.run_client(directory)
                self.assert_local_failure(value, 6)
                self.assertFalse(peer.accepted.is_set())

    def test_symlink_directory_or_socket_and_non_socket_entry_are_rejected(self):
        for mode in ['directory', 'socket', 'regular']:
            with self.subTest(mode=mode), self.endpoint() as (directory, peer):
                if mode == 'directory':
                    alias = directory.parent / (directory.name + '-link')
                    alias.symlink_to(directory, target_is_directory=True)
                    try:
                        value = self.run_client(alias)
                    finally:
                        alias.unlink()
                    self.assert_local_failure(value, 1)
                else:
                    moved = directory / 'real.sock'
                    peer.path.rename(moved)
                    if mode == 'socket':
                        peer.path.symlink_to(moved)
                    else:
                        peer.path.write_bytes(b'not a socket')
                        peer.path.chmod(0o600)
                    value = self.run_client(directory)
                    self.assert_local_failure(value, 6)
                self.assertFalse(peer.accepted.is_set())

    def test_shared_writable_ancestor_requires_sticky_protection(self):
        for mode in (0o777, 0o1777):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory(prefix='ag-parent-', dir='/tmp') as name:
                parent = Path(name).resolve()
                directory = parent / 'child'
                directory.mkdir(mode=0o700)
                parent.chmod(mode)
                peer = UnixPeer(directory)
                try:
                    value = self.run_client(directory)
                    if mode == 0o777:
                        self.assert_local_failure(value, 1)
                        self.assertFalse(peer.accepted.is_set())
                    else:
                        self.assertEqual(value['outcome'], 0, value)
                        self.assertTrue(peer.full_request.wait(1))
                finally:
                    peer.close()

    def test_bad_or_mismatched_reply_after_dispatch_is_uncertain(self):
        cases = {
            'magic': lambda b: b'BAD1' + b[4:],
            'identity': lambda b: b[:15] + bytes([b[15] ^ 1]) + b[16:],
            'target': lambda b: b[:32] + b'xx' + b[34:],
            'status': lambda b: b[:5] + b'\xff' + b[6:],
            'truncated': lambda b: b[:64],
            'extra': lambda b: b + b'x',
        }
        for name, mutate in cases.items():
            with self.subTest(name=name), self.endpoint(mutate=mutate) as (directory, peer):
                value = self.run_client(directory)
                self.assert_local_failure(value, 4, fully_sent=True)
                self.assertTrue(peer.full_request.is_set())
                self.assertEqual(len(peer.requests), 1)

    def test_complete_reply_without_eof_cannot_publish_success(self):
        with self.endpoint('hold-eof') as (directory, peer):
            value = self.run_client(directory, timeout_ms=80)
            self.assert_local_failure(value, 3, fully_sent=True)
            self.assertEqual(len(peer.requests), 1)

    def test_missing_reply_obeys_deadline_and_never_retries(self):
        with self.endpoint('withhold') as (directory, peer):
            value = self.run_client(directory, timeout_ms=80)
            self.assert_local_failure(value, 3, fully_sent=True)
            self.assertEqual(len(peer.requests), 1)

    def test_cancellation_before_connect_performs_no_transport_work(self):
        with self.endpoint() as (directory, peer):
            value = self.run_client(directory, mode='cancel-before')
            self.assert_local_failure(value, 2)
            self.assertFalse(peer.accepted.is_set())

    def test_cancellation_after_partial_frame_closes_without_dispatch(self):
        with self.endpoint() as (directory, peer):
            value = self.run_client(directory, mode='partial-cancel')
            self.assert_local_failure(value, 2)
            self.assertTrue(peer.accepted.wait(1))
            peer.release.set()
            # The peer stays available but already recorded EOF for the short
            # request before returning to accept; no response is generated.
            self.assertTrue(peer.request_recorded.wait(1))
            self.assertEqual(len(peer.requests[0]), 64)
            self.assertFalse(peer.full_request.is_set())

    def test_woken_cancellation_after_full_frame_is_uncertain_and_single_attempt(self):
        with self.endpoint('withhold') as (directory, peer):
            cancel_read, cancel_write = os.pipe()
            wake_read, wake_write = os.pipe()
            os.set_blocking(cancel_read, False)
            os.set_blocking(wake_read, False)
            try:
                process = subprocess.Popen([str(self.binary), str(directory), 'normal',
                    str(os.geteuid()), str(os.getpid()), str(cancel_read), str(wake_read), '1000'],
                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                    pass_fds=(cancel_read, wake_read))
                try:
                    self.assertTrue(peer.full_request.wait(1), 'client never submitted a complete request')
                    os.write(cancel_write, b'c')
                    os.write(wake_write, b'w')
                    stdout, stderr = process.communicate(timeout=2)
                    self.assertEqual(process.returncode, 0, stderr)
                    self.assert_local_failure(json.loads(stdout), 2, fully_sent=True)
                    self.assertEqual(len(peer.requests), 1)
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.communicate(timeout=2)
            finally:
                for fd in (cancel_read, cancel_write, wake_read, wake_write):
                    os.close(fd)

    def test_full_frame_close_after_shutdown_error_can_dispatch_and_is_uncertain(self):
        with self.endpoint() as (directory, peer):
            value = self.run_client(directory, mode='shutdown-fail')
            self.assert_local_failure(value, 5, fully_sent=True)
            self.assertTrue(peer.full_request.wait(1), 'close should deliver EOF after full frame')
            self.assertEqual(len(peer.requests), 1)

    def test_missing_endpoint_is_unavailable_without_creating_files(self):
        with tempfile.TemporaryDirectory(prefix='ag-client-', dir='/tmp') as name:
            directory = Path(name).resolve()
            directory.chmod(0o700)
            value = self.run_client(directory)
            self.assert_local_failure(value, 6)
            self.assertEqual(list(directory.iterdir()), [])

    FIXTURE = r'''
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#define _DEFAULT_SOURCE
#include "control-client.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static bool fixture_cancel;
static size_t fixture_sent, fixture_cancel_after;
static bool fixture_shutdown_fail;
static int fixture_cancel_fd=-1;
static ssize_t fixture_send(int fd,const void *data,size_t bytes,int flags) {
    if(fixture_cancel_after && bytes>fixture_cancel_after-fixture_sent)
        bytes=fixture_cancel_after-fixture_sent;
    ssize_t result=send(fd,data,bytes,flags);
    if(result>0) {
        fixture_sent+=(size_t)result;
        if(fixture_cancel_after && fixture_sent>=fixture_cancel_after)fixture_cancel=true;
    }
    return result;
}
static int fixture_shutdown(int fd,int how) {
    if(fixture_shutdown_fail){errno=EINTR;return -1;}
    return shutdown(fd,how);
}
static bool fixture_cancelled(void *unused) {
    (void)unused;
    if(fixture_cancel_fd>=0) {
        unsigned char data;
        if(read(fixture_cancel_fd,&data,1)>0)fixture_cancel=true;
    }
    return fixture_cancel;
}
#define send fixture_send
#define shutdown fixture_shutdown
#include "@CLIENT_SOURCE@"
#undef shutdown
#undef send

int main(int argc,char **argv) {
    assert(argc==8);
    ag_control_client_config config={0};
    assert(strlen(argv[1])<sizeof(config.directory));strcpy(config.directory,argv[1]);
    config.peer_uid=(uint32_t)strtoull(argv[3],NULL,10);
    config.peer_pid=(uint32_t)strtoull(argv[4],NULL,10);
    config.timeout_ms=(unsigned)strtoul(argv[7],NULL,10);
    fixture_cancel_fd=atoi(argv[5]);int wake_fd=atoi(argv[6]);
    if(!strcmp(argv[2],"cancel-before"))fixture_cancel=true;
    if(!strcmp(argv[2],"partial-cancel"))fixture_cancel_after=64;
    if(!strcmp(argv[2],"shutdown-fail"))fixture_shutdown_fail=true;
    ag_control_request request={.kind=AG_CONTROL_APP,.token=UINT64_MAX,
        .epoch=UINT64_C(0x8000000000000001),.revision=UINT64_C(0x0102030405060708)};
    strcpy(request.target,"yt");
    if(!strcmp(argv[2],"bad-request"))request.token=0;
    ag_control_client_result out;memset(&out,0xa5,sizeof(out));
    ag_control_client_result before=out;
    bool ok=ag_control_client_exchange(&config,&request,fixture_cancelled,NULL,wake_fd,&out);
    if(ok)assert(ag_control_response_matches(&out.response,&request));
    printf("{\"ok\":%s,\"outcome\":%d,\"fullySent\":%s,\"status\":%d,\"reason\":%d,\"unchanged\":%s}\n",
        ok?"true":"false",ok?(int)out.outcome:-1,ok&&out.request_fully_sent?"true":"false",
        ok?(int)out.response.status:-1,ok?(int)out.response.reason:-1,
        memcmp(&out,&before,sizeof(out))?"false":"true");
    return 0;
}
'''
