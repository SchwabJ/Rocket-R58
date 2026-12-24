"""Zwischenspeicher der Oberfläche: Der Browser fragt jedes Mal nach (no-cache + ETag aus dem Inhalt). Unverändertes geht nicht
noch einmal durchs WLAN, nach einem Update kommt sofort die neue Datei. Geprüft am Simulator und an der Firmware (web.c,
web_packen.py)."""
import pathlib
import re
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request

import hilfe  # noqa: F401  (Pfade)
import server

N = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/main"


class Zwischenspeicher(unittest.TestCase):
    def test_simulator(self):
        with tempfile.TemporaryDirectory() as t:
            datei = pathlib.Path(t) / "app.js"
            datei.write_text("alt", encoding="utf-8")
            s = server.starten(None, pathlib.Path(t), 0)
            threading.Thread(target=s.serve_forever, daemon=True).start()
            try:
                def holen(etag=None):
                    q = urllib.request.Request(f"http://127.0.0.1:{s.server_port}/app.js", headers={"If-None-Match": etag} if etag else {})
                    try:
                        with urllib.request.urlopen(q, timeout=5) as r:
                            return r.status, r.headers, r.read()
                    except urllib.error.HTTPError as e:
                        return e.code, e.headers, e.read()
                _, kopf, _ = holen()
                self.assertEqual("no-cache", kopf["Cache-Control"])
                self.assertEqual((304, b""), holen(kopf["ETag"])[::2])
                datei.write_text("neu", encoding="utf-8")   # Update
                self.assertEqual((200, b"neu"), holen(kopf["ETag"])[::2])
            finally:
                s.shutdown()
                s.server_close()

    def test_firmware_etag_folgt_dem_inhalt(self):
        def packen(inhalt):
            with tempfile.TemporaryDirectory() as t:
                (pathlib.Path(t) / "web").mkdir()
                (pathlib.Path(t) / "web/app.js").write_text(inhalt, encoding="utf-8")
                subprocess.run([sys.executable, "-B", str(N / "web_packen.py"), t + "/web", t + "/aus.c"], check=True, capture_output=True)
                return re.search(r'sizeof d0, "(\\"[0-9a-f]{16}\\")"\}', (pathlib.Path(t) / "aus.c").read_text(encoding="utf-8")).group(1)
        self.assertEqual(packen("alt"), packen("alt"))
        self.assertNotEqual(packen("alt"), packen("neu"))
        statisch = (N / "web.c").read_text(encoding="utf-8").split("static esp_err_t statisch")[1].split("\n}\n")[0]
        for teil in ('"Cache-Control", "no-cache"', '"ETag", d->etag', '"If-None-Match"', '"304 Not Modified"'):
            self.assertIn(teil, statisch)


if __name__ == "__main__":
    unittest.main()
