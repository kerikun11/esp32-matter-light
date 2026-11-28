#!/usr/bin/env python3
"""Inspect and update an ESP-IDF device through /version and /update."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
import http.client
import json
from pathlib import Path
import struct
import sys
import time
from urllib.parse import urlsplit


class OtaError(Exception):
    pass


class VerificationError(OtaError):
    pass


@dataclass(frozen=True)
class Image:
    data: bytes
    project_name: str
    version: str
    elf_sha256: str
    chip_id: int

    @classmethod
    def read(cls, path):
        data = Path(path).read_bytes()
        # esp_image_header_t (24) + first esp_image_segment_header_t (8).
        if len(data) < 288 or data[0] != 0xE9 or not 1 <= data[1] <= 16:
            raise OtaError('Not an ESP application image (use the app .bin, not a merged image).')
        if struct.unpack_from('<I', data, 32)[0] != 0xABCD5432:
            raise OtaError('ESP application descriptor is missing.')
        def string(offset):
            return data[offset:offset + 32].split(b'\0', 1)[0].decode('utf-8')
        project, version = string(80), string(48)
        digest = data[176:208].hex()
        if not project or digest == '00' * 32:
            raise OtaError('Application descriptor has no project name or ELF digest.')
        return cls(data, project, version, digest, struct.unpack_from('<H', data, 12)[0])


def find_image(build_dir):
    build_dir = Path(build_dir)
    description = json.loads((build_dir / 'project_description.json').read_text())
    app_bin = description.get('app_bin')
    if not app_bin:
        raise OtaError('Build metadata has no app_bin; run idf.py build first.')
    path = Path(app_bin)
    return path if path.is_absolute() else build_dir / path


class Device:
    def __init__(self, host, timeout=20):
        url = urlsplit(host if '://' in host else 'http://' + host)
        if url.scheme not in ('http', 'https') or not url.hostname or url.path not in ('', '/') or url.query or url.fragment or url.username or url.password:
            raise OtaError('Specify a hostname or an HTTP(S) origin without a path or credentials.')
        self.host, self.port, self.scheme, self.timeout = url.hostname, url.port, url.scheme, timeout
        self.name = host

    def connection(self, timeout=None):
        cls = http.client.HTTPSConnection if self.scheme == 'https' else http.client.HTTPConnection
        return cls(self.host, self.port, timeout=self.timeout if timeout is None else timeout)

    def info(self, timeout=None):
        conn = self.connection(timeout)
        try:
            conn.request('GET', '/version', headers={'Accept': 'application/json'})
            response = conn.getresponse()
            body = response.read(65536)
            if response.status != 200:
                raise OtaError(f'GET /version: HTTP {response.status}: {body.decode(errors="replace")}')
            info = json.loads(body)
            if not isinstance(info, dict) or not isinstance(info.get('project_name'), str):
                raise OtaError('Invalid /version response.')
            return info
        finally:
            conn.close()

    def upload(self, image, label=None):
        conn = self.connection()
        try:
            conn.putrequest('POST', '/update')
            conn.putheader('Content-Type', 'application/octet-stream')
            conn.putheader('Content-Length', str(len(image.data)))
            conn.endheaders()
            for offset in range(0, len(image.data), 65536):
                chunk = image.data[offset:offset + 65536]
                conn.send(chunk)
                if label is None:
                    print(f'\rUploading: {(offset + len(chunk)) * 100 // len(image.data):3d}%', end='', file=sys.stderr, flush=True)
            if label is None:
                print(file=sys.stderr)
            response = conn.getresponse()
            message = response.read(65536).decode(errors='replace').strip()
            if response.status != 200:
                raise OtaError(f'POST /update: HTTP {response.status}: {message}')
            print(f'[{label}] {message}' if label else message)
        finally:
            conn.close()


def verify(device, image, wait_seconds, interval=1):
    deadline = time.monotonic() + wait_seconds
    last_result = 'Device has not responded.'
    while time.monotonic() < deadline:
        try:
            info = device.info(timeout=min(device.timeout, max(.1, deadline - time.monotonic())))
            if info.get('project_name') == image.project_name and info.get('elf_sha256') == image.elf_sha256:
                if info.get('ota_state') == 'pending_verify':
                    last_result = 'New image is running but has not been confirmed.'
                else:
                    return info
            else:
                last_result = 'Device reports a different image (old firmware or rollback).'
        except (OSError, http.client.HTTPException, ValueError, OtaError) as error:
            last_result = str(error)
        time.sleep(min(interval, max(0, deadline - time.monotonic())))
    raise VerificationError(f'Upload accepted, but boot verification timed out: {last_result}')


def preflight(device, image):
    before = device.info()
    if before['project_name'] != image.project_name:
        raise OtaError('Project mismatch; no firmware was sent.')
    chip_ids = {'esp32': 0, 'esp32s2': 2, 'esp32c3': 5, 'esp32s3': 9, 'esp32c6': 13}
    target = before.get('target')
    if target in chip_ids and chip_ids[target] != image.chip_id:
        raise OtaError('Chip target mismatch; no firmware was sent.')
    return before


def update(device, image, wait_seconds=60, before=None, label=None):
    before = before or preflight(device, image)
    prefix = f'[{label}] ' if label else ''
    print(f'{prefix}Device: {before["project_name"]} {before.get("version", "unknown")}')
    print(f'{prefix}Image:  {image.project_name} {image.version} ({image.elf_sha256[:16]})')
    if before.get('elf_sha256') == image.elf_sha256 and before.get('ota_state') != 'pending_verify':
        print(f'{prefix}The requested image is already running.')
        return before
    if label:
        print(f'{prefix}Uploading firmware...')
    device.upload(image, label)
    info = verify(device, image, wait_seconds)
    print(f'{prefix}Boot verified: {info["project_name"]} {info.get("version", "")} ({image.elf_sha256[:16]})')
    return info


def parallel(devices, operation, jobs):
    results = [None] * len(devices)
    with ThreadPoolExecutor(max_workers=min(jobs, len(devices))) as executor:
        futures = {executor.submit(operation, device): index for index, device in enumerate(devices)}
        for future in as_completed(futures):
            index = futures[future]
            try:
                results[index] = (future.result(), None)
            except Exception as error:  # Report every device instead of stopping at the first failure.
                results[index] = (None, error)
    return results


def update_many(devices, image, wait_seconds=60, jobs=4):
    checks = parallel(devices, lambda device: preflight(device, image), jobs)
    if any(error for _, error in checks):
        return [('aborted' if error is None else 'failed', info, error)
                for info, error in checks]

    def run(item):
        device, before = item
        already_current = (before.get('elf_sha256') == image.elf_sha256 and
                           before.get('ota_state') != 'pending_verify')
        info = update(device, image, wait_seconds, before, device.name)
        return ('current' if already_current else 'updated', info)

    updates = parallel(list(zip(devices, (info for info, _ in checks))), run, jobs)
    return [(result[0] if error is None else 'failed',
             result[1] if error is None else None, error)
            for result, error in updates]


def positive(value):
    result = float(value)
    if not 0 < result < float('inf'):
        raise argparse.ArgumentTypeError('must be a positive finite number')
    return result


def positive_integer(value):
    result = int(value)
    if result <= 0:
        raise argparse.ArgumentTypeError('must be a positive integer')
    return result


def print_summary(devices, results):
    print('\nSummary:')
    for device, (status, info, error) in zip(devices, results):
        if error:
            detail = str(error)
        elif status == 'aborted':
            detail = 'Not sent because another device failed preflight.'
        else:
            detail = f'{info.get("version", "unknown")} ({info.get("elf_sha256", "")[:16]})'
        print(f'  {status.upper():7s} {device.name}: {detail}')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest='command', required=True)
    for name in ('info', 'update'):
        sub = subparsers.add_parser(name)
        sub.add_argument('--host', required=True, nargs='+', metavar='HOST')
        sub.add_argument('--timeout', type=positive, default=20, help='HTTP timeout in seconds')
        sub.add_argument('--jobs', type=positive_integer, default=4, help='Maximum parallel devices (default: 4)')
        if name == 'update':
            sub.add_argument('--file', type=Path)
            sub.add_argument('--build-dir', type=Path, default=Path('build'))
            sub.add_argument('--wait', type=positive, default=60, help='Boot verification timeout in seconds')
    args = parser.parse_args(argv)
    try:
        devices = [Device(host, args.timeout) for host in args.host]
        if len({(device.scheme, device.host, device.port) for device in devices}) != len(devices):
            raise OtaError('Duplicate hosts are not allowed.')
        if args.command == 'info':
            if len(devices) == 1:
                print(json.dumps(devices[0].info(), ensure_ascii=False, indent=2))
            else:
                results = parallel(devices, lambda device: device.info(), args.jobs)
                for device, (info, error) in zip(devices, results):
                    if error:
                        print(f'OTA: {device.name}: {error}', file=sys.stderr)
                    else:
                        print(f'{device.name}:')
                        print(json.dumps(info, ensure_ascii=False, indent=2))
                return 2 if any(error for _, error in results) else 0
        else:
            image = Image.read(args.file or find_image(args.build_dir))
            if len(devices) == 1:
                update(devices[0], image, args.wait)
            else:
                results = update_many(devices, image, args.wait, args.jobs)
                print_summary(devices, results)
                errors = [error for _, _, error in results if error]
                if any(isinstance(error, VerificationError) for error in errors):
                    return 3
                if errors or any(status == 'aborted' for status, _, _ in results):
                    return 2
        return 0
    except VerificationError as error:
        print(f'OTA: {error}', file=sys.stderr)
        return 3
    except (OtaError, OSError, http.client.HTTPException, ValueError, KeyError) as error:
        print(f'OTA: {error}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
