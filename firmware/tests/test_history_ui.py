"""Execute the history UI handlers with a minimal DOM and mock transport."""
from pathlib import Path
import subprocess
import unittest


class HistoryUiTests(unittest.TestCase):
    def test_history_is_manual_and_download_is_bounded(self):
        source = Path(__file__).resolve().parents[1] / 'web/history.js'
        subprocess.run(['node', '-e', r'''
const fs=require('fs'),vm=require('vm'),assert=require('assert');
const source=fs.readFileSync(process.argv[1],'utf8');
const block=source.slice(source.indexOf('  let historyLoading ='),source.lastIndexOf('})();'));
const nodes=new Map();
function node(){return {textContent:'',disabled:false,children:[],handlers:{},
 addEventListener(k,f){this.handlers[k]=f;},replaceChildren(){this.children=[];},
 append(...items){this.children.push(...items);},click(){downloads++;}};}
let downloads=0,calls=[],blobs=[];
const epoch=1800000000000; let clock=epoch;
class BrowserDate extends Date { static now(){const value=clock;clock+=100;return value;} }
const first={boot_id:42,uptime_ms:10000,oldest:1,latest:2,overwritten:0,next:1,gap:false,events:[
 {seq:1,ms:100,operation_id:1,kind:'before',source:'matter',target:0,action:0,brightness:72,flags:11,idle_seconds:0,timeout_seconds:600}]};
const second={...first,next:2,events:[{...first.events[0],seq:2,kind:'observed',ms:5200,detail:5001,brightness:10}]};
const context={Date:BrowserDate,get(id){if(!nodes.has(id))nodes.set(id,node());return nodes.get(id);},
 document:{createElement:node},request:async path=>{calls.push(path);return calls.length%2?first:second;},
 URL:{createObjectURL(){return 'blob:test';},revokeObjectURL(){}},
 Blob:class {constructor(parts){blobs.push(JSON.parse(parts[0]));}},setTimeout:f=>f()};
vm.runInNewContext(block,context);
assert.equal(calls.length,0,'loading the history code must not fetch');
const event=(kind,extra={})=>({...first.events[0],kind,...extra});
const summary=events=>context.summarizeHistory(events)[0];
let grouped=summary([
 event('accepted'),event('before',{idle_seconds:1}),event('after',{flags:8}),
 event('ir_sent',{flags:8}),event('observed',{brightness:2,detail:5000})]);
assert.equal(grouped.title,'Matterから照明OFF');
assert(grouped.lines.includes('照明ON→OFF、人感連動ON→OFF'));
assert(grouped.lines.some(s=>s.includes('在室中の照明操作に連動')));
assert(grouped.lines.includes('操作時：在室／最終人感検知から1秒／照度72%'));
assert(grouped.lines.includes('消灯IRを送信'));
assert(grouped.lines.includes('送信5.0秒後の照度：2%（操作前72%）'));
grouped=summary([event('before',{flags:0,idle_seconds:123}),event('after',{flags:0}),event('ir_sent',{flags:0}),event('observation_cancelled')]);
assert(grouped.lines.includes('状態の変更なし'));
assert(grouped.lines.some(s=>s.includes('最終人感検知から123秒')));
assert(grouped.lines.some(s=>s.includes('次のIR送信')));
grouped=summary([event('ir_received',{source:'ir',action:1,detail:67}),event('before',{source:'ir',target:1,action:2}),event('after',{source:'ir',target:1,action:2,flags:9})]);
assert.equal(grouped.title,'リモコンから照明ON信号');
assert(grouped.lines.some(s=>s.includes('同じ照明状態のIR信号')));
grouped=summary([event('before',{idle_seconds:-1}),event('after',{flags:8}),event('ir_missing')]);
assert(grouped.lines.some(s=>s.includes('人感検知履歴なし')));
assert(grouped.lines.includes('IR未送信：学習データなし'));
grouped=summary([event('ir_sent',{flags:0}),event('observed',{detail:5000})]);
assert(grouped.title.includes('履歴の一部が保存範囲外'));
assert(!grouped.lines.some(s=>s.includes('操作前')));
assert.equal(context.summarizeHistory([event('boot',{operation_id:0,seq:1}),event('occupancy',{operation_id:0,seq:2})]).length,2);
grouped=summary([event('before',{idle_seconds:0})]);
assert(grouped.lines.some(s=>s.includes('最終人感検知から0秒')));
grouped=summary([event('before',{source:'occupancy',idle_seconds:600}),event('after',{source:'occupancy',flags:2}),event('ir_sent',{source:'occupancy',flags:2})]);
assert.equal(grouped.title,'不在により自動消灯');
assert(grouped.lines.some(s=>s.includes('観測は未取得')));
grouped=summary([event('before'),event('after'),event('ir_failed',{detail:258})]);
assert(grouped.lines.includes('IR送信エラー（コード258）'));
assert(!grouped.lines.includes('消灯IRを送信'));
grouped=summary([event('rejected')]);
assert(grouped.lines.includes('要求を受け付けられませんでした'));
grouped=summary([event('before',{source:'ir',target:1}),event('after',{source:'ir',target:1})]);
assert(grouped.title.includes('元の信号は保存範囲外'));
grouped=summary([event('before',{target:2,action:1}),event('after',{target:2,action:1,flags:12})]);
assert(grouped.lines.some(s=>s.includes('常夜灯への切り替え')));

(async()=>{
 await nodes.get('history-load').handlers.click();
 assert.deepEqual(calls,['/history?limit=32','/history?limit=32&boot_id=42&after=1&through=2']);
 assert.equal(nodes.get('history-events').children.length,1);
 assert.equal(downloads,0);
 assert.equal(nodes.get('history-events').children[0].children[0].textContent,
   new Date(epoch+50-10000+100).toLocaleString('ja-JP',{hour12:false}));
 assert.equal(nodes.get('history-events').children[0].children[0].title,'起動後 0.1秒');
 first.boot_id=43; second.boot_id=43; first.uptime_ms=200;
 await nodes.get('history-download').handlers.click();
 assert.equal(downloads,1);assert.equal(blobs[0].events.length,2);
 assert.equal(nodes.get('history-load').disabled,false);
 assert.equal(blobs[0].boot_id,43);
 assert.equal(blobs[0].time_sync.boot_epoch_ms,epoch+250-200);
 assert.equal(blobs[0].time_sync.round_trip_ms,100);
 assert.equal(blobs[0].events[0].ms,100);
 assert.equal(blobs[0].next,2);
 assert(calls[3].includes('boot_id=43'));
 first.overwritten=5; second.gap=true;
 await nodes.get('history-load').handlers.click();
 assert(nodes.get('history-status').textContent.includes('取得中に古い記録が削除'));
 second.gap=false; second.boot_id=44;
 const savedRows=nodes.get('history-events').children;
 await nodes.get('history-load').handlers.click();
 assert(nodes.get('history-status').textContent.includes('デバイスが再起動'));
 assert.equal(nodes.get('history-events').children,savedRows);
 assert.equal(nodes.get('history-load').disabled,false);
})().catch(e=>{console.error(e);process.exitCode=1;});
''', str(source)], check=True)
