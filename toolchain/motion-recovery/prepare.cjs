// Assemble one changed MOTION module and preserve all other modules from C7B3.
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto'),cp=require('node:child_process');
const HERE=__dirname,ROOT=path.resolve(HERE,'../..'),M3=path.join(ROOT,'native/m3b3');
const BASE='75c255c57c646c571abce4733da66d6f19fa8c1b',ELF_SHA='49491f7b2b59c18e615c3a94127e9c7969945d3242666ab207b9ac08ffafc7b3';
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
const read=p=>fs.readFileSync(p),text=p=>read(p).toString().replace(/\r/g,'');
const assert=(condition,message)=>{if(!condition)throw Error(message);};
const fsrNames='of_luma of_downsample of_scd of_scd_finalize of_search of_filter of_scale of_warp fi_of_clear fi_of_scatter fi_of_resolve fi_mv_prep fi_mv_scatter_keys fi_mv_scatter_write fi_mv_down4 fi_resolve'.split(' ');
function arrays(header,family){let result=new Map();for(const m of header.matchAll(new RegExp(`static const uint32_t g_${family}_spv(\\d+)\\[\\] = \\{([\\s\\S]*?)\\};`,'g'))){const words=[...m[2].matchAll(/0x([a-f0-9]+)/gi)].map(x=>parseInt(x[1],16));let b=Buffer.alloc(words.length*4);words.forEach((w,i)=>b.writeUInt32LE(w,4*i));result.set(+m[1],b);}return result;}
function arrayText(family,p,b){let lines=[];for(let i=0;i<b.length;i+=32){let a=[];for(let j=i;j<Math.min(i+32,b.length);j+=4)a.push('0x'+b.readUInt32LE(j).toString(16).padStart(8,'0'));lines.push('  '+a.join(', ')+',');}return `static const uint32_t g_${family}_spv${p}[] = {\n${lines.join('\n')}\n};`;}
function run(exe,args){let r=cp.spawnSync(exe,args,{encoding:'utf8',windowsHide:true,cwd:ROOT,maxBuffer:16*1024*1024});assert(r.status===0,exe+' failed: '+(r.error?.message||'')+String(r.stderr||'').slice(-2000));return r.stdout;}
function prepare(baseline,variant){
 assert(['control','ui'].includes(variant),'Unknown variant');
 const reviewed=JSON.parse(text(path.join(HERE,'reviewed-inputs.json'))),selected=reviewed.variants[variant];
 const first=text(path.join(HERE,'control.comp')),edits=JSON.parse(text(path.join(HERE,'ui-edits.json')));
 let ui=first;for(const [a,b]of edits){assert(ui.split(a).length===2,'Unexpected first source');ui=ui.replace(a,b);}
 assert(ui===text(path.join(HERE,'ui.comp')),'UI changes extend beyond reviewed edits');
 const source=variant==='control'?first:ui;
 assert(hash(Buffer.from(source))===selected.source_sha256,'Source hash mismatch');
 fs.writeFileSync(path.join(M3,'mvfg.comp'),source);
 const elf=read(baseline);assert(hash(elf)===ELF_SHA,'Wrong baseline ELF');
 const metadata=JSON.parse(text(path.join(HERE,'baseline-modules.json'))),module=read(path.join(HERE,'spirv/'+variant+'-6.spv'));
 assert(hash(module)===selected.motion6_sha256,'SPIR-V hash mismatch');
 let manifest={variant,base_commit:BASE,baseline_elf_sha256:ELF_SHA,source_sha256:hash(Buffer.from(source)),motion6_sha256:hash(module),headers:{}};
 const cache=path.join(ROOT,'work/motion-r18-spv');fs.mkdirSync(cache,{recursive:true});
 for(const family of ['mvfg','fsr3']){
  const rel=`native/m3b3/${family}_spv.h`,original=run('git',['show',BASE+':'+rel]).replace(/\r/g,'');let header=original,data=arrays(original,family);
  if(family==='fsr3')for(const r of metadata.fsr3_extraction){const b=elf.subarray(r.offset,r.offset+r.bytes);assert(hash(b)===r.sha256,'Baseline extraction mismatch');data.set(r.pass,b);}
  else {for(const [p,b]of data)assert(elf.includes(b),'Baseline MOTION mismatch '+p);data.set(6,module);}
  for(const [p,b]of data){const f=path.join(cache,`${family}-${p}.spv`);fs.writeFileSync(f,b);run(process.env.SPIRV_VAL||'spirv-val',['--target-env','vulkan1.1',f]);header=header.replace(new RegExp(`static const uint32_t g_${family}_spv${p}\\[\\] = \\{[\\s\\S]*?\\};`),arrayText(family,p,b));if(family==='fsr3')header=header.replace(new RegExp(`(/\\* pass ${p}: [^\\n]*\\()\\d+( words\\) \\*/)`),(_,a,c)=>a+(b.length/4)+c);}
  const sizes=[...data.values()].map(b=>b.length/4).join(', ');header=header.replace(new RegExp(`(g_${family}_spv_words\\[\\d+\\] = \\{)[^}]+`),(_,a)=>a+sizes);
  const label=family==='mvfg'?'MVFG':'FSR3';const sourceData=family==='mvfg'?Buffer.from(source):Buffer.concat(fsrNames.map(n=>Buffer.from(text(path.join(M3,'fsr3',n+'.comp')))));
  const sourceHash=hash(sourceData).slice(0,16);header=header.replace(new RegExp(`(#define ${label}_SRC_HASH ")[a-f0-9]+`),(_,a)=>a+sourceHash);manifest.headers[family]={sha256:hash(Buffer.from(header)),source_hash:sourceHash};fs.writeFileSync(path.join(M3,family+'_spv.h'),header);
 }
 fs.writeFileSync(path.join(HERE,'prepared-'+variant+'.json'),JSON.stringify(manifest,null,2)+'\n');
 console.log(JSON.stringify(manifest,null,2));
}
function check(baseline,compiled){const old=read(baseline),elf=read(compiled);assert(hash(old)===ELF_SHA,'Wrong baseline ELF');let records=[];
 for(const family of ['mvfg','fsr3'])for(const [p,b]of arrays(text(path.join(M3,family+'_spv.h')),family)){let changed=family==='mvfg'&&p===6;assert((!old.includes(b))===changed,'Unexpected changed module '+family+' '+p);let offset=elf.indexOf(b);assert(offset>=0&&elf.indexOf(b,offset+1)<0,'Final module missing/duplicate');records.push({family,pass:p,changed,bytes:b.length,sha256:hash(b),offset});}
 assert(records.length===31,'Unexpected module count');let report={base_commit:BASE,baseline_elf_sha256:hash(old),new_elf_sha256:hash(elf),bytes:elf.length,unchanged_modules:30,changed_modules:1,modules:records,ps5_test:false};fs.writeFileSync(path.join(path.dirname(compiled),'elf-validation.json'),JSON.stringify(report,null,2)+'\n');console.log(`Final ELF ${hash(elf)}: only MOTION 6 replaced; other 30 modules identical to C7B3`);
}
const [command,baseline,compiled]=process.argv.slice(2);if(command==='prepare')prepare(baseline,compiled);else if(command==='check-elf')check(baseline,compiled);else throw Error('Expected prepare or check-elf');
