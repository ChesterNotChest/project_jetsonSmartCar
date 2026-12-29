import json
import os
from pathlib import Path
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_route  # noqa: F401
from tools.route_editor.file_store import (
    FileStoreError,
    load_route,
    save_route_atomic,
)
from tools.route_editor.route_model import RouteValidationError
from tools.route_editor.run_state import (
    RunState,
    RunStateError,
    RunStateStore,
    generate_session_token,
)


class FileStoreTests(TempEnvMixin, unittest.TestCase):
    def test_save_valid_route_atomic_and_load_roundtrip(self):
        route = make_route(policy="stop")
        target = self.tmp_dir / "route.json"
        self.assertEqual(target.read_text() if target.exists() else "", "")
        result = save_route_atomic(target, route)
        self.assertTrue(target.exists())
        self.assertEqual(result.path, str(target))
        self.assertGreater(result.size, 50)
        self.assertEqual(len(result.sha256), 64)
        loaded = load_route(target)
        self.assertEqual(loaded.to_dict(), route.to_dict())
        self.assertIn('"sample_failure_policy": "stop"', target.read_text(encoding="utf-8"))
        leftovers = [p for p in target.parent.iterdir() if p.name.endswith(".tmp")]
        self.assertEqual(leftovers, [])

    def test_invalid_route_rejected_and_old_file_preserved(self):
        target = self.tmp_dir / "route.json"
        good = make_route()
        save_route_atomic(target, good)
        original = target.read_bytes()
        bad = make_route()
        bad.speed_mm_s = 999
        with self.assertRaises(RouteValidationError) as ctx:
            save_route_atomic(target, bad)
        self.assertEqual(ctx.exception.code, "RANGE")
        self.assertEqual(target.read_bytes(), original)
        self.assertEqual([p for p in target.parent.iterdir() if p.name.endswith(".tmp")], [])

    def test_replace_failure_rolls_back_and_cleans_temp(self):
        target = self.tmp_dir / "route.json"
        save_route_atomic(target, make_route())
        original = target.read_bytes()

        def failing_replace(src, dst):
            raise OSError("simulated replace failure")

        with self.assertRaises(FileStoreError) as ctx:
            save_route_atomic(
                target, make_route(name="changed"), replace_func=failing_replace
            )
        self.assertEqual(ctx.exception.code, "SAVE_FAILED")
        self.assertEqual(target.read_bytes(), original)
        self.assertEqual([p for p in target.parent.iterdir() if p.name.endswith(".tmp")], [])

    def test_fsync_failure_leaves_target_and_no_temp(self):
        target = self.tmp_dir / "route.json"
        save_route_atomic(target, make_route())
        original = target.read_bytes()

        def failing_fsync(fd):
            raise OSError("simulated disk error")

        with self.assertRaises(FileStoreError) as ctx:
            save_route_atomic(target, make_route(name="new"), fsync_func=failing_fsync)
        self.assertEqual(ctx.exception.code, "SAVE_FAILED")
        self.assertEqual(target.read_bytes(), original)
        self.assertEqual([p for p in target.parent.iterdir() if p.name.endswith(".tmp")], [])

    def test_unwritable_or_missing_directory_rejected(self):
        missing = self.tmp_dir / "missing" / "route.json"
        with self.assertRaises(FileStoreError) as ctx:
            save_route_atomic(missing, make_route())
        self.assertEqual(ctx.exception.code, "SAVE_FAILED")
        directory_target = self.tmp_dir / "as_dir"
        directory_target.mkdir()
        with self.assertRaises(FileStoreError) as ctx:
            save_route_atomic(directory_target, make_route())
        self.assertEqual(ctx.exception.code, "SAVE_FAILED")

    def test_load_rejects_bad_json_bad_version_heading_and_utf8(self):
        path = self.tmp_dir / "bad.json"
        path.write_text("{not json", encoding="utf-8")
        with self.assertRaises(RouteValidationError) as ctx:
            load_route(path)
        self.assertEqual(ctx.exception.code, "BAD_JSON")
        data = make_route().to_dict()
        data["format_version"] = 99
        path.write_text(json.dumps(data), encoding="utf-8")
        with self.assertRaises(RouteValidationError) as ctx:
            load_route(path)
        self.assertEqual(ctx.exception.code, "BAD_VERSION")
        data = make_route().to_dict()
        data["start_heading_mdeg"] = 123
        path.write_text(json.dumps(data), encoding="utf-8")
        with self.assertRaises(RouteValidationError) as ctx:
            load_route(path)
        self.assertEqual(ctx.exception.code, "INVALID_HEADING")
        path.write_bytes(b"\xff\xfe\x00")
        with self.assertRaises(RouteValidationError) as ctx:
            load_route(path)
        self.assertEqual(ctx.exception.code, "BAD_JSON")

    def test_windows_reader_releases_state_during_replace(self):
        store = RunStateStore(self.tmp_dir / "last_run.json")
        state = store.load()
        store.save(state)
        state.route_id = 9
        real_replace = os.replace
        failures = [5, 32, 33]

        def busy_then_replace(src, dst):
            if failures:
                exc = PermissionError("reader busy")
                exc.winerror = failures.pop(0)
                raise exc
            return real_replace(src, dst)

        with mock.patch("os.replace", side_effect=busy_then_replace) as replace:
            store.save(state)
        self.assertEqual(replace.call_count, 4)
        self.assertEqual(len({call.args[0] for call in replace.call_args_list}), 1)
        self.assertEqual(store.load().route_id, 9)

    def test_persistent_access_denied_preserves_original(self):
        store = RunStateStore(self.tmp_dir / "last_run.json")
        state = store.load()
        store.save(state)
        state.route_id = 9
        exc = PermissionError("denied")
        exc.winerror = 5
        with mock.patch("os.replace", side_effect=exc) as replace:
            with self.assertRaises(RunStateError):
                store.save(state)
        self.assertEqual(replace.call_count, 6)
        self.assertEqual(store.load().route_id, 0)
        self.assertFalse(list(self.tmp_dir.glob("*.tmp")))

    def test_run_state_roundtrip_and_token_generation(self):
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        state = store.load()
        self.assertEqual(state.state_version, 1)
        self.assertEqual(state.request_counter, 1)
        self.assertEqual(state.session_token, "0000000000000000")
        state.session_token = generate_session_token()
        self.assertRegex(state.session_token, r"^[0-9A-F]{16}$")
        self.assertNotEqual(state.session_token, "0000000000000000")
        state.request_counter = 7
        state.route_id = 3
        state.run_id = 4
        state.last_request = {"request": 6, "verb": "EXECUTE", "frame": "@1|..."}
        state.last_response = {"request": 6, "verb": "OK", "fields": []}
        state.route_path = "C:/tmp/r.json"
        store.save(state)
        loaded = store.load()
        self.assertEqual(loaded.session_token, state.session_token)
        self.assertEqual(loaded.request_counter, 7)
        self.assertEqual(loaded.route_id, 3)
        self.assertEqual(loaded.run_id, 4)
        self.assertEqual(loaded.last_request, state.last_request)
        self.assertEqual(loaded.last_response, state.last_response)
        self.assertEqual(loaded.route_path, "C:/tmp/r.json")

    def test_run_state_corrupt_file_raises_and_controller_recovers(self):
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        store.path.parent.mkdir(parents=True, exist_ok=True)
        store.path.write_text("{broken", encoding="utf-8")
        with self.assertRaises(RunStateError) as ctx:
            store.load()
        self.assertEqual(ctx.exception.code, "STATE_INVALID")
        from tools.route_editor.controller import EditorController

        ctl = EditorController(state_store=store)
        self.assertIsNotNone(ctl.state_warning)
        self.assertEqual(ctl.run_state.session_token, "0000000000000000")

    def test_run_state_save_failure_and_id_exhaustion(self):
        bad_store = RunStateStore(self.tmp_dir / "file_as_dir" / "last_run.json")
        (self.tmp_dir / "file_as_dir").write_text("x", encoding="utf-8")
        with self.assertRaises(RunStateError) as ctx:
            bad_store.save(RunState())
        self.assertEqual(ctx.exception.code, "STATE_SAVE_FAILED")
        state = RunState(request_counter=0xFFFFFFFF)
        self.assertEqual(state.allocate_request(), 0xFFFFFFFF)
        with self.assertRaises(RunStateError) as ctx:
            state.allocate_request()
        self.assertEqual(ctx.exception.code, "ID_EXHAUSTED")
        state = RunState(route_id=0xFFFFFFFF, run_id=0xFFFFFFFF)
        with self.assertRaises(RunStateError):
            state.allocate_route_id()
        with self.assertRaises(RunStateError):
            state.allocate_run_id()


if __name__ == "__main__":
    unittest.main()
