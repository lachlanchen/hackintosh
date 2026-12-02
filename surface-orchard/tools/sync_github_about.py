"""Apply the reviewed repository About fields after private repository creation."""
import json
from pathlib import Path
import subprocess


def main():
    settings = json.loads((Path(__file__).resolve().parents[1] / ".github/repository.json").read_text())
    dest = "lachlanchen/" + settings["name"]
    api = ["gh", "api", "--hostname", "github.com"]
    path = "repos/" + dest
    repo = json.loads(subprocess.check_output([*api, path]))
    if repo.get("full_name") != dest or not repo.get("private") or not repo.get("permissions", {}).get("admin"):
        raise SystemExit("Expected the private project and repository admin access; metadata unchanged")
    for method, endpoint, data in (
        ("PATCH", path, {k: settings[k] for k in ("description", "homepage")}),
        ("PUT", path + "/topics", {"names": sorted(set(repo.get("topics", [])) | set(settings["topics"]))}),
    ):
        subprocess.run([*api, "--method", method, endpoint, "--input", "-", "--silent"],
                       input=json.dumps(data), text=True, check=True)
    print("Updated About and topics for " + dest)


if __name__ == "__main__":
    main()
