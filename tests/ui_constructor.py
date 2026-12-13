"""Exercise the UI style comparison skill against the real host baker."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def verify(cli):
    helper = Path(__file__).resolve().parents[1] / "skills/ui/aiverse-ui-constructor/scripts/compare.py"
    with tempfile.TemporaryDirectory() as temp:
        review = Path(temp) / "style options"

        def run(action, *args, success=True):
            result = subprocess.run([sys.executable, str(helper), action, "--out", str(review), *args],
                                    capture_output=True, text=True, timeout=180)
            assert (result.returncode == 0) == success, result.stderr
            assert temp not in result.stdout + result.stderr

        create = ("generate", "--cli", cli, "--style", "modern", "--seed", "42", "--accent", "#1994d3")
        run(*create)
        page = (review / "index.html").read_text(encoding="utf-8")
        assert page.count("data:image/png;base64,") == 10 and temp not in page
        choices = json.loads((review / "choices.json").read_text(encoding="utf-8"))["choices"]
        assert [c["number"] for c in choices] == list(range(1, 11))
        assert len({c["sha256"] for c in choices}) == len({c["recipe"]["accent"] for c in choices}) == 10
        assert choices[0]["recipe"]["accent"] == "#1994d3"
        selection = review / "selection.json"
        run(*create, success=False)
        run("choose", "--number", "11", success=False)
        assert not selection.exists()
        run("choose", "--number", "3")
        run("choose", "--number", "4", success=False)
        assert json.loads(selection.read_text(encoding="utf-8")) == choices[2]
        print("PASS ten UI previews, unique accents, selection and overwrite protection")


if __name__ == "__main__":
    verify(sys.argv[1])
