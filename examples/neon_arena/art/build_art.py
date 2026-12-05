"""Rebuild the original foundry meshes and deck albedo (Python, numpy, Pillow)."""
from collections import defaultdict
from pathlib import Path
from math import sin, cos, tau, pi
import json
import struct
import random
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

OUT = Path(__file__).resolve().parent
colors = dict(steel=(.30,.34,.33), iron=(.095,.115,.125), cream=(.82,.79,.65),
              navy=(.18,.31,.36), rust=(.64,.235,.11), yellow=(.87,.58,.16),
              rubber=(.053,.058,.052), silver=(.58,.62,.60), glass=(.10,.19,.20))
geometry = defaultdict(list)
node = "chassis"

def face(mat, points):
    for i in range(1,len(points)-1):
        tri=np.array([points[0],points[i],points[i+1]], dtype=float)
        normal=np.cross(tri[1]-tri[0],tri[2]-tri[0])
        length=np.linalg.norm(normal)
        if length>1e-8:
            geometry[node,mat].extend(np.concatenate((tri,np.tile(normal/length,(3,1))),axis=1))

def shell(mat, rings):
    face(mat,list(reversed(rings[0])))
    for low,high in zip(rings,rings[1:]):
        for i in range(len(low)):
            j=(i+1)%len(low)
            face(mat,[low[i],low[j],high[j],high[i]])
    face(mat,rings[-1])

def armor(mat,x,z,levels):
    # Section heights, widths, depths and fore/aft offsets define the folded plate.
    outline=[(-.68,1),(.68,1),(1,.57),(1,-.62),(.63,-1),(-.63,-1),(-1,-.62),(-1,.57)]
    shell(mat,[[(x+a*w,y,z+b*d+shift) for a,b in outline] for y,w,d,shift in levels])

def rod(mat,start,end,r1,r2=None,n=10):
    a,b=np.array(start),np.array(end)
    axis=(b-a)/np.linalg.norm(b-a)
    u=np.cross(axis,[1,0,0] if abs(axis[0])<.8 else [0,1,0])
    u/=np.linalg.norm(u)
    v=np.cross(axis,u)
    shell(mat,[[p+r*(u*cos(tau*i/n)+v*sin(tau*i/n)) for i in range(n)]
               for p,r in ((a,r1),(b,r1 if r2 is None else r2))])

def drum(mat,x,z,y,r,h,n=16):
    rod(mat,(x,y,z),(x,y+h,z),r,n=n)

def duct(x,z,r,y):
    # Open turbine annulus, twisted blades, hub and protective crossbars.
    for i in range(24):
        a,b=i*tau/24,(i+1)*tau/24
        def pt(t,rad,h): return (x+cos(t)*rad,h,z+sin(t)*rad)
        face('steel',[pt(a,r,y),pt(b,r,y),pt(b,r,y+.16),pt(a,r,y+.16)])
        face('cream',[pt(a,r,y+.16),pt(a,.81*r,y+.16),pt(b,.81*r,y+.16),pt(b,r,y+.16)])
    drum('iron',x,z,y-.04,r*.85,.06)
    for i in range(9):
        t=i*tau/9
        face('silver',[pt(t,.16*r,y+.09),pt(t+.42,.78*r,y+.06),pt(t+.71,.72*r,y+.10),pt(t+.33,.20*r,y+.12)])
    drum('yellow',x,z,y+.09,r*.21,.08)

def leg(side,z,reach,height,plate):
    hip=(side*.41,height,z)
    knee=(side*reach,height*.94,z+.21)
    ankle=(side*(reach+.12),.12,z-.14)
    rod('iron',hip,knee,.14)
    rod(plate,knee,ankle,.155,.074,6)
    rod('silver',(side*(reach-.09),height*.8,z+.22),(ankle[0],.20,z-.03),.048)
    rod('steel',(knee[0]-.09,knee[1],knee[2]),(knee[0]+.09,knee[1],knee[2]),.15)
    armor('rubber',ankle[0],ankle[2],[(.035,.13,.23,.08),(.16,.08,.14,0)])

def save(name):
    blob=bytearray()
    doc=dict(asset={'version':'2.0','generator':'CREST foundry model tools'},scene=0,scenes=[{'nodes':[]}],
             nodes=[],meshes=[],materials=[],bufferViews=[],accessors=[])
    for mat,rgb in colors.items():
        doc['materials'].append(dict(name=mat,doubleSided=True,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1],metallicFactor=.16,roughnessFactor=.83)))
    for group in dict.fromkeys(key[0] for key in geometry):
        primitives=[]
        for (part,mat),vertices in geometry.items():
            if part!=group: continue
            arr=np.array(vertices,dtype='<f4')
            attrs={}
            for semantic,values in [('POSITION',arr[:,:3]),('NORMAL',arr[:,3:])]:
                data=values.tobytes()
                view=len(doc['bufferViews'])
                doc['bufferViews'].append(dict(buffer=0,byteOffset=len(blob),byteLength=len(data)))
                blob.extend(data)
                attrs[semantic]=len(doc['accessors'])
                doc['accessors'].append(dict(bufferView=view,componentType=5126,type='VEC3',count=len(values),
                                             min=values.min(0).tolist(),max=values.max(0).tolist()))
            primitives.append(dict(attributes=attrs,material=list(colors).index(mat)))
        idx=len(doc['nodes'])
        doc['scenes'][0]['nodes'].append(idx)
        doc['nodes'].append(dict(mesh=idx,name=group))
        doc['meshes'].append(dict(primitives=primitives))
    doc['buffers']=[dict(byteLength=len(blob))]
    header=json.dumps(doc,separators=(',',':')).encode()
    header+=b' '*(-len(header)%4)
    (OUT/(name+'.glb')).write_bytes(struct.pack('<4sIII4s',b'glTF',2,28+len(header)+len(blob),len(header),b'JSON')+
                                    header+struct.pack('<I4s',len(blob),b'BIN\0')+blob)
    geometry.clear()

# N-01: broad ceramic pauldrons, a recessed visor, an offset carbine and two walking legs.
armor('navy',0,0,[(.52,.34,.28,0),(.84,.48,.38,0),(1.19,.53,.31,-.04)])
armor('cream',0,.02,[(.89,.47,.34,0),(1.09,.53,.36,0),(1.24,.31,.23,-.09)])
armor('iron',0,.06,[(1.18,.24,.22,0),(1.50,.22,.19,.03)])
armor('cream',0,.06,[(1.40,.24,.23,0),(1.60,.17,.17,-.03)])
rod('iron',(.57,.94,.14),(.57,.94,1.07),.12,.085)
rod('steel',(.57,.94,.82),(.57,.94,1.13),.105)
for s in [-1,1]:
    armor('cream',s*.51,-.04,[(.83,.16,.25,0),(1.16,.24,.34,0),(1.27,.15,.25,-.02)])
    rod('navy',(s*.51,.95,0),(s*.57,.72,.28),.15,.10)
    node='left' if s<0 else 'right'
    leg(s,-.02,.34,.66,'navy')
    node='chassis'
save('n01')

for name in ['crawler','warden']:
    boss=name=='warden'
    plate='yellow' if boss else 'rust'
    armor('iron',0,0,[(.26,.36,.54,0),(.55,.62,.86,0),(.72,.49,.72,0)])
    armor(plate,0,0,[(.56,.56,.75,0),(.80,.51,.74,-.05),(1.01,.28,.42,-.17)])
    for z in [-.48,-.28,-.08]:
        rod('iron',(-.24,.96,z),(.24,.96,z),.046,n=6)
    for s in [-1,1]:
        rod('silver',(s*.22,.55,.58),(s*.26,.43,1.0),.11,.014,6)
        for i,z in enumerate([-.54,0,.49] if boss else [-.43,.38]):
            node='left' if (s<0)^(i%2==0) else 'right'
            leg(s,z,1.0 if boss else .78,.63,plate)
    node='chassis'
    if boss:
        duct(0,-.23,.42,1.0)
        for s in [-1,1]: rod('steel',(s*.46,.83,.1),(s*.52,.85,1.04),.11,.08)
    save(name)

armor('rust',0,0,[(.13,.22,.60,0),(.37,.40,.72,-.03),(.49,.26,.51,-.09)])
for s in [-1,1]:
    rod('iron',(0,.28,0),(s*.68,.28,-.10),.1)
    duct(s*.75,-.1,.47,.32)
    rod('steel',(s*.22,.25,.35),(s*.28,.20,.76),.08,.055)
save('sentinel')

armor('rust',0,0,[(.24,.55,.85,0),(.70,.81,.92,0),(.89,.64,.76,-.07)])
armor('cream',0,0,[(.90,.40,.47,-.08),(1.22,.34,.37,-.06)])
for s in [-1,1]:
    armor('rubber',s*.73,0,[(.02,.22,.76,0),(.26,.24,1.00,0),(.57,.22,.85,0)])
    for i in range(9):
        z=-.77+i*.19
        rod('steel',(s*.73-.21,.56,z),(s*.73+.21,.56,z),.054,n=6)
    rod('iron',(s*.21,1.00,.27),(s*.21,1.00,1.14),.11,.08)
save('juggernaut')

# Machine-shop fixtures. All dimensions below are in arena metres.
armor('iron',0,0,[(0,.49,.48,0),(.12,.49,.48,0),(.19,.43,.41,0)])
drum('rust',0,0,.16,.39,.75)
for y in [.23,.53,.85]: drum('steel',0,0,y,.42,.055)
duct(0,0,.39,.95)
for s in [-1,1]:
    rod('yellow',(s*.44,.16,-.30),(s*.44,1.03,-.30),.038)
    rod('yellow',(s*.44,1.03,-.30),(s*.44,1.03,.28),.038)
save('compressor')
drum('iron',0,0,0,1,.09,32)
duct(0,0,.94,.09)
for z in [-.6,-.3,0,.3,.6]:
    width=(.8**2-z*z)**.5
    rod('iron',(-width,.31,z),(width,.31,z),.037,n=8)
save('intake')
for x in [-1.65,1.65]:
    armor('steel',x,0,[(0,.54,.57,0),(.18,.50,.53,0),(.23,.38,.40,0)])
    for z in [-.31,.31]:
        rod('yellow',(x,.20,z),(x,2.65,z),.11,n=6)
    for i in range(3):
        rod('iron',(x,.25+i*.76,-.31),(x,.98+i*.76,.31),.064)
for z in [-.32,.32]:
    for y in [2.38,2.99]: rod('yellow',(-1.95,y,z),(1.95,y,z),.105,n=6)
    for i in range(7):
        a=-1.90+i*.54
        rod('yellow',(a,2.43 if i%2==0 else 2.94,z),(a+.54,2.94 if i%2==0 else 2.43,z),.065)
rod('iron',(.49,2.78,0),(.49,1.62,0),.045)
drum('rust',.49,0,1.38,.17,.24)
save('gantry')
for z in [-.38,.38]:
    rod('rust',(-1.9,.54,z),(1.9,.54,z),.225,n=16)
    for x in [-1.57,-.55,.55,1.57]: rod('steel',(x-.045,.54,z),(x+.045,.54,z),.269,n=16)
for x in [-1.5,1.5]: armor('iron',x,0,[(0,.20,.68,0),(.40,.16,.57,0)])
save('pipe_rack')

# Baked diffuse canvas: concrete aggregate, form joints, drains, scuffed lane paint.
rng=np.random.default_rng(2189)
rnd=random.Random(2189)
W,H=2048,1280
coarse=Image.fromarray(rng.integers(65,155,(32,56),dtype=np.uint8)).resize((W,H),Image.Resampling.BICUBIC)
grain=np.asarray(coarse).astype(float)*.21+rng.normal(0,4,(H,W))
im=Image.fromarray(np.clip(grain[:,:,None]+np.array([116,111,96]),0,255).astype('uint8'))
d=ImageDraw.Draw(im)
for y in range(0,H,200):
    for x in range(-180+(y//200%2)*120,W,360):
        d.line((x,y,x+358,y),fill=(71,70,61),width=3)
        d.line((x,y,x,y+200),fill=(77,75,65),width=3)
        for xx in (x+7,x+353):
            d.ellipse((xx,y+6,xx+3,y+9),fill=(68,67,60))
for _ in range(220):
    x,y=rnd.randrange(W),rnd.randrange(H)
    path=[(x,y)]
    for j in range(rnd.randrange(2,9)):
        x+=rnd.randrange(-3,9);y+=rnd.randrange(1,7);path.append((x,y))
    d.line(path, fill=(101,98,86),width=1)
paint=Image.new('RGBA',(W,H))
p=ImageDraw.Draw(paint)
sand=(211,169,83,230); chalk=(220,216,189,210)
p.rounded_rectangle((71,82,W-72,H-83),radius=48,outline=sand,width=10)
for x in [260, W-500]:
    for y in [115,H-340]:
        p.rectangle((x,y,x+240,y+208),outline=chalk,width=5)
        for i in range(8):
            xx=x+i*30
            p.polygon([(xx,y+186),(xx+14,y+186),(xx+27,y+202),(xx+13,y+202)],fill=sand)
def font(size):
    return ImageFont.truetype('arialbd.ttf',size)
p.text((W//2,160),'FOUNDRY   /   07',font=font(55),fill=chalk,anchor='mm')
for i,(x,y) in enumerate([(300,135),(W-460,135),(300,H-322),(W-460,H-322)]):
    p.text((x,y),f'0{i+1}',font=font(58),fill=chalk)
for x in [740,1300]:
    for y in range(340,1050,100): p.rectangle((x,y,x+6,y+49),fill=sand)
p.text((W//2,H-156),'HEAVY LIFT',font=font(36),fill=sand,anchor='mm')
alpha=np.array(paint.getchannel('A')).astype(float)
alpha*=rng.uniform(.32,1,(H,W))
alpha[rng.random((H,W))<.11]=0
paint.putalpha(Image.fromarray(alpha.astype('uint8')))
im.paste(paint,mask=paint.getchannel('A'))
im.save(OUT/'foundry_deck.jpg',quality=90)
