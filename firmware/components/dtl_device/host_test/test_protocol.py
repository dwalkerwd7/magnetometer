"""Checks the firmware's protocol code against the real embed_dtl library, without a board."""

import subprocess
import time
from pathlib import Path

import pytest
from embed_dtl import Connected, Gap, ProtocolError, Reply, SerialLink, Values, detect_baud, open_serial, parse_value, read_lines, request

HERE = Path(__file__).parent


@pytest.fixture(scope="session")
def binary(tmp_path_factory):
    out = tmp_path_factory.mktemp("build") / "fake_board"
    subprocess.run(
        ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
         "-I", HERE.parent / "include", HERE / "fake_board.c", HERE.parent / "dtl_protocol.c",
         "-lutil", "-o", out],
        check=True,
    )
    return out


@pytest.fixture
def port(binary):
    proc = subprocess.Popen([binary], stdout=subprocess.PIPE, text=True)
    yield proc.stdout.readline().strip()
    crashed = proc.poll()
    proc.kill()
    proc.wait()
    assert crashed is None, f"fake board exited with {crashed}"


@pytest.fixture
def ser(port):
    with open_serial(port, 921600) as s:
        yield s


def drain(link, seconds):
    end, events = time.monotonic() + seconds, []
    while time.monotonic() < end:
        while not link.events.empty():
            events.append(link.events.get())
        time.sleep(0.01)
    return events


def test_baud_is_detected(ser):
    assert detect_baud(ser) == 921600


def test_baud_is_detected_after_line_noise(ser):
    ser.write(b"\xff\x00\x81garbage")
    assert detect_baud(ser, bauds=[921600]) == 921600


@pytest.mark.parametrize("asked, used", [(500, 500), (0, 1), (99999, 7959), (99999999999999999999999, 7959)])
def test_rate_reports_the_rate_in_use(ser, asked, used):
    assert request(ser, "RATE", asked).int_arg() == used


@pytest.mark.parametrize("args", [(), ("fast",), ("-5",), ("1.5",), (1, 2)])
def test_bad_rate(ser, args):
    with pytest.raises(ProtocolError, match="usage"):
        request(ser, "RATE", *args)


def test_unknown_and_too_long_commands(ser):
    with pytest.raises(ProtocolError, match="unknown command: NOPE"):
        request(ser, "NOPE")
    with pytest.raises(ProtocolError, match="too long"):
        request(ser, "X" * 500)
    assert request(ser, "BAUD?").int_arg() == 921600  # still working afterwards


def test_firmware_can_add_a_command(ser):
    assert list(request(ser, "ECHO", "-12.5").args) == ["-12.5"]
    for args in [(), (1, 2)]:
        with pytest.raises(ProtocolError, match="usage: ECHO"):
            request(ser, "ECHO", *args)


def test_log_messages_stay_on_one_line(ser):
    ser.write(b"RATE 500\n")
    logs = []
    for line in read_lines(ser):
        if line.startswith(b"#"):
            logs.append(line)
        if line.startswith(b"OK RATE"):
            break
    assert logs == [b"# rate 500 7,9.000  ", b"# " + b"0" * 124]
    assert all(parse_value(line) is None for line in logs)


def test_streams_without_gaps_across_rate_change_and_wraparound(port):
    with SerialLink(port) as link:
        events = drain(link, 0.5)
        link.send("RATE", 2000)
        events += drain(link, 2.0)
    values = [v for e in events if isinstance(e, Values) for v in e.values]
    assert Connected(921600) in events
    assert any(isinstance(e, Reply) and e.text == "OK RATE 2000" for e in events)
    assert not [e for e in events if isinstance(e, Gap)]
    assert 3000 < len(values) < 4300
    assert set(values) == {0.0, 1.0}
