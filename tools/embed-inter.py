import sys,io
from pathlib import Path
sys.path.insert(0,str(Path(__file__).parent/'.assetdeps'))
from fontTools.ttLib import TTFont
from fontTools import subset
source=Path(sys.argv[1])
font=TTFont(recalcBBoxes=False,recalcTimestamp=False)
font.importXML(source/'assets/source/fonts/Inter-Medium.ttx')
options=subset.Options(); options.hinting=True
sub=subset.Subsetter(options=options); sub.populate(unicodes=range(32,256)); sub.subset(font)
out=io.BytesIO(); font.save(out); data=out.getvalue()
assets=Path('roblox-ext/source/overlay/assets'); assets.mkdir(exist_ok=True)
(assets/'font_inter_medium.h').write_text('#pragma once\n// Inter Medium, from the supplied Clean Imgui Menu. See Inter-LICENSE.txt.\ninline unsigned char font_inter_medium[] = {\n'+','.join(str(x) for x in data)+'\n};\n')
(assets/'Inter-LICENSE.txt').write_bytes((source/'assets/fonts/Inter-LICENSE.txt').read_bytes())
print('Embedded Inter Medium:',len(data),'bytes')
