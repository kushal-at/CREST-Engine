"""Author vector fighter animation, then validate/render/export using AssetEngine MCP."""
import argparse, hashlib, json, math, shutil, subprocess, time
from pathlib import Path
from PIL import Image

ROSTER = [('cinder','#dba32a','#ffe38a'),('glacier','#388dcc','#94eeff'),
          ('viper','#58a85b','#cefa84'),('wraith','#8864c1','#e7c4ff'),
          ('raze','#c53947','#ff9091'),('volt','#c6a33e','#fff2a4')]
ROWS = ['idle','walk','jump','crouch','punch','kick','uppercut','guard','hurt','fall','victory','special']

def fighter_svg(color, light):
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="1536" height="2304" viewBox="0 0 2048 3072"><defs>'
           f'<linearGradient id="cloth"><stop stop-color="{light}"/><stop offset=".45" stop-color="{color}"/><stop offset="1" stop-color="#141b2a"/></linearGradient>'
           '<linearGradient id="skin"><stop stop-color="#f3c4a0"/><stop offset=".5" stop-color="#c28d70"/><stop offset="1" stop-color="#6e4b45"/></linearGradient>'
           '<linearGradient id="steel"><stop stop-color="#758594"/><stop offset=".45" stop-color="#222c3a"/><stop offset="1" stop-color="#0b101b"/></linearGradient></defs>']
    for row, action in enumerate(ROWS):
        for frame in range(8):
            t = frame/7; wave = math.sin(t*math.pi); cycle = math.sin(frame*math.pi/4)
            hip=[112,150]; neck=[118,79]; head=[121,58]
            legs=[([102,153],[91,187],[77,224]),([121,153],[139,187],[153,224])]
            arms=[([102,91],[80,115],[107,109]),([130,92],[153,112],[169,88])]
            dy=cycle*1.5; tilt=0
            if action=='walk':
                legs=[([104,150],[102+cycle*24,186],[112+cycle*39,224]),([123,150],[121-cycle*24,186],[124-cycle*39,224])]; dy=-abs(cycle)*4
            if action=='jump':
                legs=[([104,150],[88,173],[99,201]),([123,150],[147,169],[161,185])]; arms[1]=([130,92],[154,78],[147,53])
            if action=='crouch':
                dy=43; legs=[([104,150],[79,156],[65,181]),([123,150],[156,155],[162,181])]
            if action=='punch':
                arms[1]=([130,92],[154+wave*24,101-wave*8],[169+wave*66,88]); tilt=wave*6
            if action=='kick':
                legs[1]=([123,150],[142+wave*34,187-wave*55],[153+wave*86,224-wave*101]); arms[1]=([130,92],[143,111],[151,87]); tilt=-wave*7
            if action=='uppercut':
                dy=12-wave*16; arms[1]=([130,92],[152,115-wave*45],[164,115-wave*90]); tilt=wave*5
            if action=='guard':
                arms=[([102,91],[110,111],[141,70]),([130,92],[151,95],[145,56])]; dy=4
            if action=='hurt':
                tilt=-17*wave; arms=[([102,91],[81,109],[64,96]),([130,92],[153,105],[179,97])]
            if action=='special':
                arms=[([102,91],[135,116],[173,109]),([130,92],[165,98],[209,97])]; tilt=wave*7
            if action=='victory':
                arms=[([102,91],[83,64],[91,37]),([130,92],[151,60],[144,31])]
            transform=f'translate({frame*256} {row*256})'
            out.append(f'<g transform="{transform}"><g transform="translate(0 {dy:.2f}) rotate({tilt:.2f} 112 215)" stroke="#080e18" stroke-linejoin="round">')
            if action=='fall':
                out.append(f'<g transform="rotate({35+55*t} 112 218)">')
            # Jointed limbs have a dark outer silhouette and shaped highlights.
            for n,(a,b,c) in enumerate(legs):
                out.append(f'<path d="M{a[0]} {a[1]} L{b[0]} {b[1]} L{c[0]} {c[1]}" fill="none" stroke="#090e18" stroke-width="25" stroke-linecap="round"/>')
                out.append(f'<path d="M{a[0]} {a[1]} L{b[0]} {b[1]} L{c[0]} {c[1]}" fill="none" stroke="url(#steel)" stroke-width="20" stroke-linecap="round"/>')
                out.append(f'<path d="M{a[0]+2} {a[1]} L{b[0]+3} {b[1]}" fill="none" stroke="{color}" stroke-width="8"/>')
                out.append(f'<path d="M{b[0]-7} {b[1]+4} L{c[0]-8} {c[1]+1} L{c[0]+15} {c[1]+4} L{c[0]+19} {c[1]+10} L{c[0]-12} {c[1]+10} Z" fill="url(#steel)" stroke-width="2"/>')
                out.append(f'<path d="M{b[0]-5} {b[1]+5} L{c[0]-3} {c[1]-4}" stroke="{color}" stroke-width="5"/>')
            out.append('<path d="M100 78 Q82 84 94 117 L96 151 Q112 164 135 151 L140 108 Q151 86 130 78 Z" fill="url(#skin)" stroke-width="3"/>')
            out.append('<path d="M100 80 L110 84 L109 139 L118 145 L128 135 L129 80 L140 85 L135 149 L95 149 L94 91 Z" fill="url(#cloth)" stroke-width="2"/>')
            out.append(f'<path d="M113 88 L112 127 M119 95 L120 124 M112 106 L124 106 M113 117 L123 117" fill="none" stroke="#61463e" stroke-width="2"/>')
            out.append(f'<path d="M93 140 L138 140 L138 151 L94 151 Z" fill="#131b28" stroke-width="2"/><rect x="111" y="142" width="13" height="7" rx="1" fill="{light}"/>')
            out.append(f'<path d="M107 150 L125 150 L133 193 L114 183 L101 194 Z" fill="url(#cloth)" stroke-width="2"/><path d="M117 155 L120 179" stroke="{light}" stroke-width="2"/>')
            for a,b,c in arms:
                out.append(f'<path d="M{a[0]} {a[1]} L{b[0]} {b[1]} L{c[0]} {c[1]}" fill="none" stroke="#080e18" stroke-width="22" stroke-linecap="round"/>')
                out.append(f'<path d="M{a[0]} {a[1]} L{b[0]} {b[1]} L{c[0]} {c[1]}" fill="none" stroke="url(#skin)" stroke-width="17" stroke-linecap="round"/>')
                mx=(b[0]+c[0])*.5; my=(b[1]+c[1])*.5
                out.append(f'<path d="M{mx} {my} L{c[0]} {c[1]}" stroke="url(#steel)" stroke-width="19" stroke-linecap="round"/>')
                out.append(f'<path d="M{mx-2} {my-3} L{c[0]-2} {c[1]-3}" stroke="{color}" stroke-width="5"/>')
                out.append(f'<ellipse cx="{c[0]+3}" cy="{c[1]}" rx="10" ry="9" fill="url(#skin)" stroke-width="2"/>')
            out.append('<path d="M111 78 L111 65 L130 65 L132 81" fill="url(#skin)" stroke-width="2"/>')
            out.append('<path d="M104 57 Q100 34 119 33 Q141 34 140 57 L135 77 L109 76 Z" fill="url(#steel)" stroke-width="3"/>')
            out.append(f'<path d="M108 48 L138 48 L139 58 L111 58 Z" fill="url(#skin)" stroke-width="1"/><path d="M113 52 L122 54 M130 54 L138 51" stroke="#171723" stroke-width="3"/>')
            out.append(f'<path d="M121 54 L126 54 M132 54 L136 53" stroke="{light}" stroke-width="2"/>')
            out.append('<path d="M109 59 L138 58 L135 75 L119 81 L109 74 Z" fill="url(#cloth)" stroke-width="2"/>')
            out.append(f'<path d="M118 63 L134 62 M119 68 L132 67 M119 73 L130 71" stroke="#162131" stroke-width="2"/><path d="M103 40 L116 36 L116 43" fill="{color}" stroke="none"/>')
            if color=='#c6a33e':
                out.append('<path d="M77 46 L121 13 L162 46 Z" fill="#b89d6d" stroke="#2b2830" stroke-width="3"/><path d="M87 44 L121 19 L151 44 M101 43 L121 22 L135 43" fill="none" stroke="#e2c99c" stroke-width="2"/><path d="M78 47 L163 47" stroke="#e2c99c" stroke-width="4"/>')
            if action=='fall': out.append('</g>')
            out.append('</g></g>')
    out.append('</svg>'); return ''.join(out)

def arena_svg():
    s=['<svg xmlns="http://www.w3.org/2000/svg" width="1600" height="900" viewBox="0 0 1600 900"><defs><linearGradient id="sky" x2="0" y2="1"><stop stop-color="#080e1e"/><stop offset=".65" stop-color="#243042"/><stop offset="1" stop-color="#b67a54"/></linearGradient><linearGradient id="floor" x2="0" y2="1"><stop stop-color="#45505a"/><stop offset="1" stop-color="#111622"/></linearGradient><radialGradient id="moon"><stop stop-color="#e5e9d6"/><stop offset=".8" stop-color="#99a6ac"/><stop offset="1" stop-color="#647383"/></radialGradient></defs><rect width="1600" height="900" fill="url(#sky)"/><circle cx="1080" cy="230" r="106" fill="url(#moon)"/>']
    for k in range(4):
        points=' '.join(f'{i*100},{390+k*65+math.sin(i*1.7+k)*80}' for i in range(17))
        s.append(f'<polygon points="0,800 {points} 1600,800" fill="{["#202a3d","#192333","#17212e","#111b26"][k]}"/>')
    for x in (110,1490):
        s.append(f'<g transform="translate({x} 0)"><path d="M-48 690 L-39 285 L-61 278 L-64 260 L64 260 L61 278 L39 285 L48 690 Z" fill="#111923" stroke="#58606a" stroke-width="3"/><path d="M-29 290 L-26 675 M28 290 L26 675" stroke="#333f4e" stroke-width="6"/><path d="M-90 260 Q-35 248 0 200 Q35 248 90 260 Z" fill="#101823" stroke="#646670" stroke-width="3"/><path d="M-70 692 L70 692 L90 724 L-90 724 Z" fill="#29303c" stroke="#59616a" stroke-width="3"/></g>')
    s.append('<path d="M230 655 L230 470 L800 335 L1370 470 L1370 655 Z" fill="#101a26"/><path d="M170 476 Q450 455 800 310 Q1150 455 1430 476 L1360 488 Q1000 438 800 365 Q600 438 240 488 Z" fill="#151d28" stroke="#6c7075" stroke-width="4"/>')
    for x in range(300,1350,120):
        s.append(f'<rect x="{x}" y="480" width="16" height="182" fill="#41404a"/><rect x="{x+4}" y="484" width="4" height="170" fill="#7e716a"/>')
    s.append('<rect y="657" width="1600" height="64" fill="#29323e"/><path d="M0 661 L1600 661 M0 678 L1600 678 M0 705 L1600 705" stroke="#727579" stroke-width="3"/><rect y="721" width="1600" height="179" fill="url(#floor)"/>')
    for x in range(-800,2401,140): s.append(f'<path d="M{800+(x-800)*.45} 721 L{x} 900" stroke="#68717b" stroke-opacity=".25" stroke-width="2"/>')
    for y in (740,772,817,878): s.append(f'<path d="M0 {y} L1600 {y}" stroke="#7a8187" stroke-opacity=".25" stroke-width="2"/>')
    s.append('<ellipse cx="800" cy="806" rx="232" ry="46" fill="none" stroke="#a59b82" stroke-opacity=".35" stroke-width="3"/><ellipse cx="800" cy="806" rx="218" ry="40" fill="none" stroke="#a59b82" stroke-opacity=".25" stroke-width="2"/></svg>')
    return ''.join(s)

def main():
    p=argparse.ArgumentParser(); p.add_argument('--assetengine',required=True); p.add_argument('--output',required=True); a=p.parse_args()
    out=Path(a.output).resolve(); out.mkdir(parents=True,exist_ok=True)
    proc=subprocess.Popen([a.assetengine,'--root',str(out/'assetengine-project'),'mcp'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,encoding='utf8'); seq=0
    def req(method,params):
        nonlocal seq
        seq+=1; proc.stdin.write(json.dumps(dict(jsonrpc='2.0',id=seq,method=method,params=params))+'\n'); proc.stdin.flush()
        r=json.loads(proc.stdout.readline()); assert 'error' not in r,r; return r['result']
    def tool(name,args):
        r=req('tools/call',dict(name='assetengine_'+name,arguments=args)); assert not r.get('isError'),r; return r['structuredContent']
    records=[]
    try:
        req('initialize',dict(protocolVersion='2025-11-25',capabilities={},clientInfo=dict(name='mortal2d-assets',version='1')))
        proc.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n'); proc.stdin.flush()
        project=tool('project_create',dict(name='MORTAL2D original fighter animation'))['project']
        icon='<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256"><rect width="256" height="256" rx="44" fill="#0c1422"/><circle cx="128" cy="128" r="106" fill="#101d30" stroke="#d6b777" stroke-width="8"/><path d="M56 185 L56 70 L91 70 L128 128 L165 70 L200 70 L200 185 L169 185 L169 123 L128 179 L87 123 L87 185 Z" fill="#d6b777"/><path d="M86 214 L170 214" stroke="#d34d3e" stroke-width="8"/></svg>'
        for name,svg in [(n,fighter_svg(c,l)) for n,c,l in ROSTER]+[('arena',arena_svg()),('icon',icon)]:
            asset=tool('asset_create',dict(project_id=project['id'],name=name,svg=svg))['asset']
            valid=tool('asset_validate',dict(asset_id=asset['id']))['validation']; assert valid['status']=='PASS',valid
            job=tool('job_submit',dict(asset_id=asset['id'],kind='export',timeout_ms=60000))['job']
            deadline=time.monotonic()+75
            while job['state'] in ('queued','running','cancel_requested'):
                assert time.monotonic()<deadline,job
                time.sleep(.1); job=tool('job_status',dict(job_id=job['id']))['job']
            assert job['state']=='succeeded',job
            for artifact in job['artifacts']:
                ext='.png' if artifact['media_type']=='image/png' else '.svg'; dest=out/(name+ext)
                shutil.copyfile(artifact['path'],dest); assert hashlib.sha256(dest.read_bytes()).hexdigest()==artifact['sha256']
            # Matrix's native decoder supports TGA. Retain AssetEngine PNG/SVG exports too.
            with Image.open(out/(name+'.png')) as img:
                img.convert('RGBA').save(out/(name+'.tga'))
                if name=='icon': img.save(out/'mortal2d.ico',sizes=[(16,16),(32,32),(48,48),(64,64),(128,128),(256,256)])
            records.append(dict(name=name,asset=asset,validation=valid,export_job=job)); print('EXPORTED',name,flush=True)
        (out/'manifest.json').write_text(json.dumps(dict(generator='AssetEngine MCP SVG pipeline',project=project,rows=ROWS,columns=8,cell=192,assets=records),indent=2))
    finally:
        proc.stdin.close(); proc.wait(timeout=10)

if __name__=='__main__': main()
