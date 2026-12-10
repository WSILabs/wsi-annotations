"""The documentation, tested: every example in docs/python.md runs and shows what the library
does, and every public name has a docstring."""
import doctest
import inspect
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]
GUIDE = ROOT / "docs" / "python.md"


def test_the_guide_runs_as_written(monkeypatch):
    pytest.importorskip("shapely")  # the guide shows shapely and numpy alongside
    monkeypatch.chdir(ROOT)  # its paths are from the repository's root
    result = doctest.testfile(str(GUIDE), module_relative=False, encoding="utf-8",
                              optionflags=doctest.ELLIPSIS | doctest.NORMALIZE_WHITESPACE)
    assert result.attempted > 0
    assert result.failed == 0, f"{result.failed} of the guide's examples failed (output above)"


def _public():
    for name in wa.__all__:
        obj = getattr(wa, name)
        if inspect.isclass(obj) or inspect.isfunction(obj):
            yield name, obj
            if inspect.isclass(obj):
                for member, value in vars(obj).items():
                    if member.startswith("_") or member in getattr(obj, "_fields", ()):
                        continue  # NamedTuple fields are documented by the class
                    if isinstance(value, (property, classmethod, staticmethod)) or inspect.isfunction(value):
                        yield f"{name}.{member}", value


def test_every_public_name_has_a_docstring():
    def doc(value):
        target = value.fget if isinstance(value, property) else getattr(value, "__func__", value)
        return inspect.getdoc(target)

    missing = [name for name, value in _public() if not doc(value)]
    assert missing == []
