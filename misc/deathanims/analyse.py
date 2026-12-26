import re,sys,json,math,collections
lines=[l.split('] ',1)[-1].strip() for l in open(sys.argv[1],errors='replace') if 'DEATHANIM' in l]
tiki=None; data=collections.OrderedDict(); seen=collections.Counter()
cur=None
for l in lines:
    t=l.split()
    if t[1]=='tiki': tiki=t[2]; 
    if 'german' not in (tiki or ''): continue
    if t[1]=='anim':
        seen[t[2]]+=1; cur=t[2]+('' if seen[t[2]]==1 else '#%d'%seen[t[2]]); data[cur]={'len':float(t[4]),'s':[]}
    elif t[1]=='s':
        v=l.split(); f=lambda k,n=3: [float(x) for x in v[v.index(k)+1:v.index(k)+1+n]]
        data[cur]['s'].append(dict(t=float(v[3]),pel=f('pel'),head=f('head'),tilt=f('tilt',1)[0],dir=f('dir',1)[0],knee=f('knee',2),hip=f('hip',2),elbow=f('elbow',2),lh=f('lhand'),rh=f('rhand'),lf=f('lfoot'),rf=f('rfoot')))
out={}
def compass(d):
    d=(d+360)%360
    return ['forward','forward-left','left','back-left','back','back-right','right','forward-right'][int(((d+22.5)%360)//45)]
for k,a in data.items():
    s=a['s']
    if not s: continue
    p0=s[0]['pel']; z0=p0[2]
    zs=[x['pel'][2] for x in s]; hz=[x['head'][2] for x in s]
    zmin=min(hz); 
    down=next((x['t'] for x in s if x['head'][2]<z0*0.6),None)   # head below 60% of start hip height
    flat=next((x['t'] for x in s if x['tilt']>70),None)
    end=s[-1]
    trav=math.hypot(end['pel'][0]-p0[0],end['pel'][1]-p0[1])
    tdir=math.degrees(math.atan2(end['head'][1]-end['pel'][1],end['head'][0]-end['pel'][0]))
    kmax=max(max(x['knee']) for x in s); kt=next((x['t'] for x in s if max(x['knee'])>60),None)
    settle=next((x['t'] for x in s if abs(x['pel'][2]-end['pel'][2])<6 and abs(x['head'][2]-end['head'][2])<6 and x['t']>=(down or 0)),a['len'])
    hands=max(max(x['lh'][2],x['rh'][2])-x['pel'][2] for x in s)
    out[k]=dict(len=a['len'],startHip=round(z0,1),endHip=round(zs[-1],1),endHead=round(end['head'][2],1),
        headDownAt=down,settledAt=settle,lyingAt=flat,endTilt=round(end['tilt']),fallsTo=compass(tdir) if end['tilt']>45 else 'upright',
        hipTravel=round(trav,1),kneeMax=round(kmax),kneesBendAt=kt,handsHigh=round(hands,1))
for k,v in out.items(): print(k,v)
json.dump(out,open(sys.argv[2],'w'),indent=1)
