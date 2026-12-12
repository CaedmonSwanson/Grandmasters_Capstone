from pathlib import Path
import json
P=Path(__file__).resolve().parent
summary=json.loads((P/'data/summary.json').read_text())
data=json.dumps(summary,separators=(',',':')).replace('</','<\\/')
(P/'report.html').write_text((P/'report_template.html').read_text().replace('__DATA__',data))
print(P/'report.html')
