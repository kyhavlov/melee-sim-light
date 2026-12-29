#!/usr/bin/env node
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {createReadStream} from 'node:fs';
import * as fs from 'node:fs/promises';
import {createServer} from 'node:http';
import {createRequire} from 'node:module';
import path from 'node:path';
import {spawn, spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {parseArgs} from 'node:util';

const directory=path.dirname(fileURLToPath(import.meta.url));
const {values,positionals}=parseArgs({allowPositionals:true,options:{
  'viewer-root':{type:'string',default:path.resolve(directory,'../../build/viewer')},
  'output-dir':{type:'string'},
  'browser-path':{type:'string'},
  help:{type:'boolean',short:'h'},
}});
if(values.help){
  console.log('Usage: node tools/viewer/export_video.mjs --output-dir DIR [--viewer-root build/viewer] [--browser-path CHROME] TRACE.msltrace.json ...\nExports 1280×720 H.264 MP4s at 60 fps, with 0.5s opening and 1s closing holds. Requires Playwright, Chromium, and FFmpeg. Existing outputs are never overwritten.');
  process.exit(0);
}
assert(values['output-dir']&&positionals.length,'Provide --output-dir and at least one MSLTRACE1 file. Use --help for usage.');
const {chromium}=createRequire(import.meta.url)('playwright');
const viewerRoot=await fs.realpath(values['viewer-root']);
await fs.access(path.join(viewerRoot,'tools/viewer/slippi-viewer/dist/index.js'));
await fs.access(path.join(viewerRoot,'tools/viewer/msltrace1.js'));
assert.equal(spawnSync('ffmpeg',['-version'],{stdio:'ignore'}).status,0,'FFmpeg must be installed.');
const outputDirectory=path.resolve(values['output-dir']);
await fs.mkdir(outputDirectory,{recursive:true});
const existing=new Set(await fs.readdir(outputDirectory));
const jobs=[];
const names=new Set();
for(const input of positionals){
  const source=await fs.realpath(input);
  const contents=await fs.readFile(source);
  const trace=JSON.parse(contents);
  assert.equal(trace.format,'MSLTRACE1');
  const stem=path.basename(source).replace(/\.msltrace\.json$|\.json$/,'');
  assert(!names.has(stem),`Duplicate output name: ${stem}`);names.add(stem);
  const output=path.join(outputDirectory,`${stem}.mp4`);
  for(const suffix of ['.mp4','.partial.mp4','.poster.png','.video.json']){
    assert(!existing.has(stem+suffix),`Output already exists: ${path.join(outputDirectory,stem+suffix)}`);
  }
  jobs.push({source,trace,output,stem,sha256:createHash('sha256').update(contents).digest('hex')});
}
const pageHtml=await fs.readFile(path.join(directory,'video.html'));
const types={'.js':'text/javascript','.json':'application/json','.css':'text/css','.zip':'application/zip','.svg':'image/svg+xml'};
const server=createServer(async(request,response)=>{
  try{
    const pathname=decodeURIComponent(new URL(request.url,'http://localhost').pathname);
    if(pathname==='/'){
      response.writeHead(200,{'Content-Type':'text/html'});response.end(pageHtml);return;
    }
    if(!pathname.startsWith('/tools/viewer/')){response.writeHead(404);response.end();return;}
    const filename=await fs.realpath(path.resolve(viewerRoot,`.${pathname}`));
    if(!filename.startsWith(viewerRoot+path.sep)){response.writeHead(403);response.end();return;}
    response.writeHead(200,{'Content-Type':types[path.extname(filename)]??'application/octet-stream'});
    createReadStream(filename).pipe(response);
  }catch(error){response.writeHead(error.code==='ENOENT'?404:500);response.end(String(error.message));}
});
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
const origin=`http://127.0.0.1:${server.address().port}`;
let browser;
const completed=[];
const started=Date.now();
try{
  browser=await chromium.launch({headless:true,executablePath:values['browser-path']});
  for(const job of jobs){
    const page=await browser.newPage({viewport:{width:1280,height:720},deviceScaleFactor:1});
    const errors=[];
    page.on('pageerror',error=>errors.push(error.message));
    // Renderer mode has no icon buttons, so the viewer's optional remote icon font is unnecessary.
    await page.route('https://fonts.googleapis.com/**',route=>route.fulfill({contentType:'text/css',body:''}));
    await page.goto(origin);
    await page.waitForFunction(()=>typeof window.loadTrace==='function');
    const frames=await page.evaluate(({trace,stem})=>window.loadTrace(trace,stem),job);
    assert(Number.isInteger(frames)&&frames>0,'Trace must contain frames.');
    await page.waitForFunction(()=>document.querySelector('slippi-viewer').shadowRoot.querySelector('svg[viewBox] path'));
    await page.evaluate(()=>window.setTraceFrame(0));
    await page.screenshot({path:path.join(outputDirectory,`${job.stem}.poster.png`)});
    const temporary=job.output.replace(/\.mp4$/,'.partial.mp4');
    const encoder=spawn('ffmpeg',['-hide_banner','-loglevel','error','-n',
      '-f','image2pipe','-vcodec','png','-framerate','60','-i','pipe:0',
      '-an','-c:v','libx264','-threads','4','-preset','fast','-crf','18',
      '-pix_fmt','yuv420p','-movflags','+faststart',temporary],{stdio:['pipe','ignore','pipe']});
    let encoderError='';encoder.stderr.on('data',data=>encoderError+=data);
    encoder.stdin.on('error',()=>{});
    const encoded=new Promise((resolve,reject)=>{
      encoder.once('error',reject);
      encoder.once('close',code=>code===0?resolve():reject(new Error(`FFmpeg exited ${code}: ${encoderError}`)));
    });
    encoded.catch(()=>{});
    const write=buffer=>new Promise((resolve,reject)=>encoder.stdin.write(buffer,error=>error?reject(error):resolve()));
    try{
      let screenshot=await page.screenshot();
      for(let i=0;i<30;i++)await write(screenshot);
      for(let frame=0;frame<frames;frame++){
        if(frame>0){await page.evaluate(frame=>window.setTraceFrame(frame),frame);screenshot=await page.screenshot();}
        await write(screenshot);
        if(frame%120===0)console.log(`${job.stem}: frame ${frame}/${frames}`);
      }
      for(let i=0;i<60;i++)await write(screenshot);
      encoder.stdin.end();
      await encoded;
      assert.deepEqual(errors,[],'Browser rendering errors');
      await fs.rename(temporary,job.output);
    }finally{
      if(encoder.exitCode===null)encoder.kill();
      await fs.rm(temporary,{force:true});
      await page.close();
    }
    const record={source:job.source,source_sha256:job.sha256,output:job.output,
      trace_frames:frames,video_frames:frames+90,fps:60,width:1280,height:720,
      duration_seconds:(frames+90)/60,opening_hold_seconds:.5,closing_hold_seconds:1,
      audio:false,presentation:job.trace.metadata?.presentation};
    completed.push(record);
    await fs.writeFile(job.output.replace(/\.mp4$/,'.video.json'),JSON.stringify(record,null,2)+'\n');
    console.log(`EXPORTED ${job.output} (${record.duration_seconds.toFixed(2)}s)`);
  }
  console.log(`COMPLETE: ${completed.length} videos in ${((Date.now()-started)/1000).toFixed(1)}s`);
}finally{
  if(browser)await browser.close();
  await new Promise(resolve=>server.close(resolve));
}
