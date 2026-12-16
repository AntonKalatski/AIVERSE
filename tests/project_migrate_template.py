"""Migrate a throwaway copy of the pre-5.0 catalog template using aiversebuild."""

import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def snapshot(project):
    return {path.relative_to(project).as_posix(): path.read_bytes()
            for path in project.rglob('*') if path.is_file()}


def check(build_tool, template):
    with tempfile.TemporaryDirectory(prefix='migrate-catalog-') as work:
        project = Path(work) / 'Survival'
        shutil.copytree(template, project, symlinks=True,
                        ignore=shutil.ignore_patterns('.git', '.aiverse-cache', 'Builds', 'build'))
        if any(path.is_symlink() for path in project.rglob('*')):
            raise ValueError('Use a regular project template without symbolic links')

        def migrate(*flags):
            run = subprocess.run([build_tool, '--project', project, '--migrate', '--json', *flags],
                                 capture_output=True, text=True, timeout=60)
            assert run.returncode == 0, f'aiversebuild exited with status {run.returncode}'
            return json.loads(run.stdout)

        before = snapshot(project)
        preview = migrate('--dry-run')
        assert preview['dryRun'] and not preview['applied'] and not preview['errors']
        assert snapshot(project) == before
        direct = template.name in {'perk_arena', 'boss_arena', 'topdown_arena', 'road_race'}
        expected = ({('direct-control', 'game.json'), ('direct-control', 'rules.json')} if direct else
                    {('actor-mode', 'rules.json'), ('actor-royale', 'rules/royale.json')})
        assert expected <= {(change['step'], change['file']) for change in preview['changes']}
        result = migrate()
        assert result['applied'] and result['changes'] == preview['changes']
        after = snapshot(project)
        assert before.keys() <= after.keys()
        assert {file for file, data in after.items() if before.get(file) != data} == {
            change['file'] for change in result['changes']}
        if direct:
            for name in ('game.json', 'rules.json'):
                converted, count = re.subn(rb'"topDown"(?=\s*:)', b'"directControl"', before[name])
                assert count == 1 and after[name] == converted
        else:
            assert re.search(rb'"mode"\s*:\s*"lastStanding"', after['rules.json'])
            assert re.search(rb'"lastStanding"\s*:', after['rules/royale.json'])
        again = migrate()
        assert again['fromFormat'] == 5 and not again['changes'] and not again['errors']
        assert after == snapshot(project)
        print(f'PASS {template.name} copy, {len(before)} files, {len(result["changes"])} reviewed changes, byte-stable second run')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-tool', type=Path, required=True)
    parser.add_argument('--template', type=Path, required=True)
    args = parser.parse_args()
    check(args.build_tool, args.template)
