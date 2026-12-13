from pathlib import Path
import json,shutil,sys,tempfile
sys.path.insert(0,str(Path('tools/mcp').resolve()))
from workspace_stdio import run

def verify(binary):
    with tempfile.TemporaryDirectory() as work:
        project=Path(work)/'Triplanar'
        shutil.copytree('demos/model-triplanar',project)
        model='content/models/copy.glb'
        (project/model).parent.mkdir(exist_ok=True,parents=True)
        shutil.copyfile(project/'models/sculpt.glb',project/model)
        opened=('map_open',{'file':'maps/gallery.json'})
        inspect=('map_get',{'path':'entities[0]'})
        initial=json.loads((project/'maps/gallery.json').read_text())['entities'][0]
        renderer={'asset':model,'materials':{'*':'stone'}}
        components={**initial.get('components',{}),'StaticModel':renderer}
        patch=('entity_update',{'index':0,'set':{'components':components}})
        replies=run(binary,project,[opened,('material_list',{'type':'sculpt'}),inspect,patch,inspect,
                    ('undo',{}),inspect,('redo',{}),('map_save',{})])
        assert all('failure' not in row for row in replies),[i for i,row in enumerate(replies) if 'failure' in row]
        assert replies[1]['files']['stone']=='content/materials/stone.material.json'
        assert replies[4]['value']['components']==components
        assert replies[6]['value']==replies[2]['value']
        after=run(binary,project,[opened,inspect])
        assert after[1]['value']==replies[4]['value']
        print('MCP material index, model and wildcard slot, undo, redo, save and fresh-process reopen passed')

if __name__=='__main__':
    verify(sys.argv[1])
