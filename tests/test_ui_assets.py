"""Validate bundled artwork inventories and native PNG contracts."""
import hashlib
import json
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets/blueglass"


class ArtworkInventoryTests(unittest.TestCase):
    def test_application_icon_is_vita_ready_and_packaged_for_livearea(self):
        icon = ROOT / "assets/livearea/icon0.png"
        data = icon.read_bytes()
        self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack(">II", data[16:24]), (128, 128))
        self.assertEqual(data[24:29], bytes((8, 3, 0, 0, 0)))
        self.assertIn(b"PLTE", data)
        self.assertIn(b"tRNS", data)
        cmake = (ROOT / "CMakeLists.txt").read_text()
        packaging = cmake[cmake.index("vita_create_vpk("):]
        self.assertRegex(packaging,
                         r"\$\{CMAKE_CURRENT_SOURCE_DIR\}/assets/livearea/icon0\.png\s+"
                         r"sce_sys/icon0\.png(?:\s|\))")
        self.assertNotIn("assets/livearea/sources/", packaging)

    def test_livearea_gate_and_background_are_vita_ready_and_packaged(self):
        livearea = ROOT / "assets/livearea"
        for name,size in (("startup.png",(280,158)),("bg0.png",(840,500))):
            data = (livearea / name).read_bytes()
            self.assertEqual(data[:8],b"\x89PNG\r\n\x1a\n",name)
            self.assertEqual(struct.unpack(">II",data[16:24]),size,name)
            self.assertEqual(data[24:29],bytes((8,3,0,0,0)),name)
        template = (livearea / "template.xml").read_text()
        self.assertIn('style="psmobile"',template)
        self.assertIn("<image>bg0.png</image>",template)
        self.assertIn("<startup-image>startup.png</startup-image>",template)
        for name in ("sources/startup.png","sources/bg.png"):
            self.assertTrue((livearea / name).is_file(),name)
        cmake = (ROOT / "CMakeLists.txt").read_text()
        packaging = cmake[cmake.index("vita_create_vpk("):]
        for name in ("template.xml","startup.png","bg0.png"):
            self.assertRegex(packaging,
                             r"\$\{CMAKE_CURRENT_SOURCE_DIR\}/assets/livearea/" + re.escape(name) +
                             r"\s+sce_sys/livearea/contents/" + re.escape(name) + r"(?:\s|\))")
        self.assertNotIn("assets/livearea/sources/",packaging)

    def test_every_console_has_a_tightly_fitted_header_logo(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        platforms = re.search(r"set\(VP_BLUEGLASS_LOGOS\s+(.*?)\)",cmake,re.S).group(1).split()
        names = {name.replace("platform_", "header_", 1) for name in platforms}
        self.assertEqual({p.stem for p in (ASSETS / "headers").glob("*.png")}, names)
        self.assertIn("assets/blueglass/headers/", cmake)
        for name in names:
            data = (ASSETS / "headers" / f"{name}.png").read_bytes()
            width, height = struct.unpack(">II", data[16:24])
            self.assertTrue(1 <= width <= 128 and 1 <= height <= 64, name)
            self.assertEqual(data[25], 6, name)
            self.check_png(ASSETS / "headers" / f"{name}.png", (width,height), 64*1024)

    def test_every_logo_is_packaged_at_native_size(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        names = re.search(r"set\(VP_BLUEGLASS_LOGOS\s+(.*?)\)",cmake,re.S).group(1).split()
        self.assertEqual(len(names),25)
        self.assertEqual({p.stem for p in (ASSETS / "logos").glob("*.png")},set(names))
        for name in names:
            self.check_png(ASSETS / "logos" / f"{name}.png",(128,128),512*1024)

    def test_four_wallpapers_and_thumbnails_replace_legacy_backgrounds(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        names = re.search(r"set\(VP_WALLPAPERS\s+(.*?)\)",cmake,re.S).group(1).split()
        self.assertEqual(names,["dark-blue","violet","blue-waves","light-blue"])
        expected = {f"{prefix}{name}.png" for name in names for prefix in ("","wallpaper_")}
        self.assertEqual({p.name for p in (ASSETS / "wallpapers").glob("*.png")},expected)
        self.assertNotIn("assets/blueglass/backgrounds/",cmake)
        self.assertFalse(list((ASSETS / "backgrounds").glob("*.png")))
        for name in names:
            self.check_png(ASSETS / "wallpapers" / f"{name}.png",(960,544),2*1024*1024)
            self.check_png(ASSETS / "wallpapers" / f"wallpaper_{name}.png",(240,136),512*1024)
        provenance=json.loads((ASSETS / "wallpapers/provenance.json").read_text())
        self.assertEqual(len(provenance),4)
        for entry in provenance:
            self.assertRegex(entry["sha256_source"],r"^[0-9a-f]{64}$")
            self.assertTrue((ASSETS / entry["file"]).is_file())
            self.assertTrue((ASSETS / entry["thumbnail"]).is_file())

    def test_graphic_symbols_and_inter_weights_are_explicitly_bundled(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        names = re.search(r"set\(VP_BLUEGLASS_UI\s+(.*?)\)",cmake,re.S).group(1).split()
        self.assertTrue({"console_surface", "console_focus"}.issubset(names))
        for name in names:
            size={"ui_buttons":(128,128), "focus":(96,96), "console_focus":(96,96),
                  "console_surface":(136,170)}.get(name,(64,64))
            self.check_png(ASSETS / "ui" / f"{name}.png",size,512*1024)
        artwork = json.loads((ASSETS / "provenance.json").read_text())
        romm = next(entry for entry in artwork if entry["file"] == "ui/ui_romm.png")
        self.assertEqual(romm["source"], "ui/ui_romm.png")
        self.assertEqual(romm["upstream_git_blob"],
                         "491e995d35661dbdc4f87cd2960f2ff87a336cf5")
        self.assertEqual(hashlib.sha256((ASSETS / "ui/ui_romm.png").read_bytes()).hexdigest(),
                         romm["sha256_source"])
        for weight,expected in (("Regular",400),("Medium",500),("SemiBold",600),("Bold",700)):
            data=(ASSETS / "fonts" / f"Inter-{weight}.ttf").read_bytes()
            self.assertEqual(data[:4],b"\x00\x01\x00\x00")
            tables=struct.unpack(">H",data[4:6])[0]
            os2=None
            for index in range(tables):
                record=12+index*16
                if data[record:record+4]==b"OS/2":
                    os2=struct.unpack(">I",data[record+8:record+12])[0]
                    break
            self.assertIsNotNone(os2,weight)
            self.assertEqual(struct.unpack(">H",data[os2+4:os2+6])[0],expected,weight)
        self.assertIn("SIL OPEN FONT LICENSE",(ASSETS / "fonts/OFL.txt").read_text())
        self.assertTrue((ASSETS / "NOTICE.md").is_file())
        self.assertTrue(json.loads((ASSETS / "provenance.json").read_text()))
        self.assertNotIn("?token=",(ASSETS / "provenance.json").read_text())

    def test_retired_art_trees_are_absent(self):
        self.assertFalse((ROOT / "assets/legacy").exists())
        self.assertFalse((ROOT / "assets/aurora").exists())
        self.assertNotIn("assets/aurora", (ROOT / "scripts/prepare-blueglass.py").read_text())

    def check_png(self,path,size,limit):
        data=path.read_bytes()
        self.assertEqual(data[:8],b"\x89PNG\r\n\x1a\n",str(path))
        self.assertEqual(struct.unpack(">II",data[16:24]),size,str(path))
        self.assertEqual(data[24],8,str(path))
        self.assertIn(data[25],(2,6),str(path))
        self.assertEqual(data[28],0,str(path))
        self.assertLessEqual(len(data),limit,str(path))


if __name__ == "__main__":
    unittest.main()
