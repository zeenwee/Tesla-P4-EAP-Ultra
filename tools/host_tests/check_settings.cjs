// Exercise the real settings renderer, including hardware-dependent request fan-out.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const html = fs.readFileSync(path.join(__dirname, '../../P4-CAN-Universal-v3.29.3/dashboard_source.html'),'utf8');
const section = (from, to) => { const p = html.indexOf(from), q = html.indexOf(to, p); assert(p > 0 && q > p); return html.slice(p,q); };
const source = section('  function networkKind(', '  function fillPins(');
const nodes = {}, calls = [], S = {busy:{},page:'p-set'}, fmt = {int:v=>String(v||0)};
const $ = id => nodes[id] ||= {dataset:{},style:{},classList:{toggle(){}}};
const hw = [...html.matchAll(/data-hardware="(eth|wifi)" hidden/g)].map(x=>({dataset:{hardware:x[1]},hidden:true}));
let sys = null;
const document = {hidden:false,querySelectorAll:sel=>sel==='[data-hardware]'?hw:[],documentElement:{getAttribute(){return 'light'}}};
function txt(id,x){ $(id).textContent=x; }
const setDisabled = (id,v)=>$(id).disabled=v;
const setSw = (id,v)=>$(id).value=v;
const noop=()=>{};
const api = new Function('S','$','fmt','document','txt','setSw','setDisabled','setPortalUi','renderRelay','renderFilter','apDirty','fillPins','safe','refreshBluetooth',source+'\nreturn {refreshSettings, networkKind, ethernetUrl};')(
  S,$,fmt,document,txt,setSw,setDisabled,noop,noop,noop,false,noop,
  async url=>{calls.push(url);return url==='/api/system/stats'?sys:null},async()=>calls.push('/api/s3xy/stats'));
(async()=>{
  const info={fwVersion:'P4-3CAN-ETH-V1.1',chipRevision:302,buildVariant:'rev3',elfSha256:'a'.repeat(64),uiSha256:'b'.repeat(64),buildId:'example',boardCode:1,boardType:'ETH-M(IP101)',ethLinkUp:true,ethLinkMbps:100,networkState:'DIRECT',ethFallback:true,ethIp:'192.168.77.1'};
  assert(hw.length>=7);
  let count=0;
  for(const [patch,kind] of [[{},'eth'],[{networkState:'LINK_DOWN',ethLinkUp:false},'eth'],[{networkState:'WAITING_DHCP'},'eth'],[{networkState:'READY',ethFallback:false},'eth'],[{boardCode:2,boardType:'WIFI-C6'},'wifi'],[{boardCode:3,boardType:'WIFI-C5',buildVariant:'legacy'},'wifi'],[{boardCode:0,boardType:'UNKNOWN'},''],[null,''],[{},'eth']]) {
    sys = patch && {...info,...patch}; calls.length=0;
    await api.refreshSettings();
    assert.equal(api.networkKind(sys),kind);
    for(const el of hw) assert.equal(el.hidden,el.dataset.hardware!==kind);
    assert.equal($('netUnknown').hidden,!!kind);
    const radio = calls.filter(url=>/^\/api\/(wifi|s3xy)\//.test(url));
    assert.equal(radio.length,kind==='wifi'?4:0);
    if(sys) {
      assert.equal($('fwElf').textContent,'a'.repeat(16));
      assert.equal($('fwUi').textContent,'b'.repeat(16));
      assert($('fwKernel').textContent.includes(sys.buildVariant==='legacy'?'pre-v3':'post-v3'));
    }
    if(kind==='eth') {
      assert.equal(!$('ethCopy').disabled,['DIRECT','READY'].includes(sys.networkState));
      if(!$('ethCopy').disabled) assert.equal($('ethUrl').textContent,'http://192.168.77.1/');
    }
    ++count;
  }
  for (const ethIp of ['0.0.0.0','999.1.0.3','1.2.3.4:8080','']) assert.equal(api.ethernetUrl({...info,ethIp}),'');
  console.log(`Settings: ${count} board/state transitions, invalid IP rejection, failures=0 skipped=0`);
})().catch(e=>{console.error(e);process.exitCode=1});
