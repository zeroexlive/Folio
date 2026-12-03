'use strict';
// Small, deliberately limited VS Code CommonJS compatibility host.
const Module=require('module'),path=require('path');
const commands=new Map();const subscriptions=[];
class Disposable {constructor(fn){this.fn=fn;}dispose(){if(this.fn){this.fn();this.fn=null;}}}
const msg=async (...args)=>{console.log(String(args[0]));return undefined;};
const api={Disposable,version:'1.0.0',commands:{registerCommand(id,fn){commands.set(id,fn);return new Disposable(()=>commands.delete(id));},async executeCommand(id,...args){if(!commands.has(id))throw Error('Unsupported or unknown command '+id);return commands.get(id)(...args);}},window:{showInformationMessage:msg,showWarningMessage:msg,showErrorMessage:msg},workspace:{getConfiguration(){return {get:(k,d)=>d,has:()=>false};}}};
const load=Module._load;Module._load=function(id,...args){return id==='vscode'?api:load.call(this,id,...args);};
(async()=>{let ext;try{const file=path.resolve(process.argv[2]);ext=require(file);if(typeof ext.activate==='function')await ext.activate({subscriptions,extensionPath:path.resolve(process.argv[4]||path.dirname(file)),asAbsolutePath:p=>path.resolve(process.argv[4]||path.dirname(file),p)});await api.commands.executeCommand(process.argv[3]);}finally{try{if(ext&&typeof ext.deactivate==='function')await ext.deactivate();}finally{for(const d of subscriptions)if(d&&d.dispose)d.dispose();}}})().catch(e=>{console.error(e.stack||e);process.exitCode=1;});
