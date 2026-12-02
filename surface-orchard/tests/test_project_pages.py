import json
from pathlib import Path
import re
import unittest
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]


class ProjectPagesTests(unittest.TestCase):
    def test_language_navigation_and_local_links(self):
        pages = {ROOT / "README.md", *(ROOT / "i18n").glob("README.*.md")}
        self.assertEqual(len(pages), 11)
        for page in pages:
            content = page.read_text()
            with self.subTest(page=page.name):
                paths = lambda line: re.findall(r"\]\(([^)]+)\)", line)
                self.assertEqual({(page.parent / p).resolve() for p in paths(content.splitlines()[0])}, pages)
                for target in paths(content):
                    link = urlsplit(target)
                    if not link.scheme and link.path:
                        self.assertTrue((page.parent / link.path).is_file(), target)
                self.assertIn("https://github.com/sponsors/lachlanchen", content)

    def test_project_metadata(self):
        data = json.loads((ROOT / ".github/repository.json").read_text())
        self.assertEqual(data["name"], "surface-orchard")
        self.assertLessEqual(len(data["topics"]), 20)
        self.assertEqual(len(data["topics"]), len(set(data["topics"])))
        self.assertTrue(all(re.fullmatch("[a-z0-9-]{1,50}", t) for t in data["topics"]))
