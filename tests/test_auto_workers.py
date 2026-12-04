"""`-n auto` picks workers from free cores (tests/conftest.py auto_workers)."""

from conftest import auto_workers


def test_idle_machine_uses_every_core():
    assert auto_workers(18, 0.0) == 18
    assert auto_workers(4, 0.3) == 4


def test_load_takes_cores_away():
    assert auto_workers(18, 10.0) == 8
    assert auto_workers(18, 9.4) == 9


def test_at_least_two_and_never_more_than_cores():
    assert auto_workers(18, 40.0) == 2
    assert auto_workers(1, 0.0) == 2
    assert auto_workers(8, -1.0) == 8
