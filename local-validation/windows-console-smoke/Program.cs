using System.Collections;
using System.Diagnostics;
using System.Linq.Expressions;
using System.Net.WebSockets;
using System.Reflection;
using System.Runtime.Loader;
using System.Threading.Channels;
using System.Text.Json;

if (args.Length != 2) throw new ArgumentException("Usage: ConsoleSmoke <release-app-dir> <compiled-hub-peer | --usb-readonly>");
var directory = Path.GetFullPath(args[0]);
AssemblyLoadContext.Default.Resolving += (ctx, name) =>
{
    var path = Path.Combine(directory, name.Name + ".dll");
    return File.Exists(path) ? ctx.LoadFromAssemblyPath(path) : null;
};
var assembly = AssemblyLoadContext.Default.LoadFromAssemblyPath(Path.Combine(directory,"DSPiConsole.Core.dll"));
Type LinkType(string name) => assembly.GetType("DSPiConsole.Core.Link." + name, throwOnError:true)!;
object? Prop(object o,string name) => o.GetType().GetProperty(name)!.GetValue(o);
Task InvokeAsync(object o,string name,params object?[] values) =>
    (Task)o.GetType().GetMethod(name)!.Invoke(o,values)!;
async Task<object> ReadAsync(object o,string name,params object?[] values)
{
    var task=InvokeAsync(o,name,values);
    await task.WaitAsync(TimeSpan.FromSeconds(6));
    return Prop(task,"Result")!;
}
void Check(bool ok,string message) { if(!ok)throw new InvalidOperationException(message); }
async Task Until(Func<bool> condition,string message)
{
    using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(5));
    try { while(!condition())await Task.Delay(15,deadline.Token); }
    catch(OperationCanceledException) { throw new InvalidOperationException(message); }
}
if(args[1]=="--usb-readonly"){
    var usb=AssemblyLoadContext.Default.LoadFromAssemblyPath(Path.Combine(directory,"DSPiConsole.Usb.dll"));
    var type=usb.GetType("DSPiConsole.Usb.Transport.UsbTransport",throwOnError:true)!;
    using var transport=(IDisposable)Activator.CreateInstance(type)!;
    type.GetMethod("Start")!.Invoke(transport,null);
    try{await Until(()=>Prop(transport,"IsConnected") is true,"The shipped USB client could not open DSPi");}
    catch(InvalidOperationException){
        var found=((IEnumerable)Prop(transport,"AvailableDevices")!).Cast<object>().Count();
        Console.Error.WriteLine($"Live USB read unavailable: {found} device(s) opened for enumeration; {Prop(transport,"ErrorMessage") ?? "no control connection"}");
        Environment.ExitCode=2;
        return;
    }
    Console.WriteLine("Live USB protocol: "+Prop(transport,"Protocol"));
    byte[]? Read(byte request,ushort index,int size){
        object?[] call={request,(ushort)0,index,size,null};
        var code=type.GetMethod("ControlIn")!.Invoke(transport,call);
        return code?.ToString()=="Ok"&&call[4] is byte[] b&&b.Length>=size?b:null;
    }
    var platform=Read(0x20,0x0102,7)??Prop(transport,"LegacyPlatformReply") as byte[];
    Check(platform is {Length:>=4},"No platform/version reply");
    if(platform!.Length>=7)Console.WriteLine($"Live USB board: {(platform[0]==1?"RP2350":"RP2040")}, DSPi {platform[4]}.{platform[5]}.{platform[6]}");
    var profile=Read(0x40,0x0202,16);
    var fitted=Read(0x14,0x0d02,8);
    if(profile!=null)Console.WriteLine($"Live USB parameter layout: {profile[0]}");
    if(fitted!=null)Console.WriteLine($"Live USB Pico radio: {(fitted[0]==0?"fitted":"not fitted")}");
    var effect=Read(0x30,0x0702,1);
    if(effect!=null)Console.WriteLine("Live USB Loudness GET returned a valid byte: "+(effect[0]<=1));
    return;
}
using var socket=new HubFixtureSocket(args[1]);
var clientType=LinkType("LinkClient");
var endpointType=LinkType("LinkEndpoint");
var endpoint=Activator.CreateInstance(endpointType,"127.0.0.1",11915,"/link",false,null)!;
var openerType=clientType.GetConstructors().Single().GetParameters()[0].ParameterType;
var opener=Expression.Lambda(openerType, Expression.Constant(Task.FromResult<WebSocket>(socket)),
    Expression.Parameter(endpointType), Expression.Parameter(typeof(CancellationToken))).Compile();
using var client=(IDisposable)Activator.CreateInstance(clientType,opener,"1.1.7-beta3")!;
await InvokeAsync(client,"ConnectAsync",endpoint,"Windows release smoke",null,null).WaitAsync(TimeSpan.FromSeconds(8));
await Until(()=>Prop(Prop(client,"State")!,"Phase")?.ToString()=="AwaitingAuth","PIN challenge not received");
var role=Enum.Parse(LinkType("LinkRole"),"Admin");
var token=await ReadAsync(client,"PairAsync","482913","Windows release smoke",role);
Check(token is string { Length: > 0 },"Pairing did not issue a token");
await Until(()=>((IEnumerable)Prop(client,"Devices")!).Cast<object>().Any(),"No DSPi inventory");
var device=((IEnumerable)Prop(client,"Devices")!).Cast<object>().Single();
Check(Convert.ToInt32(Prop(device,"WireVersion"))==38,"Wrong inventory protocol");
byte handle=Convert.ToByte(Prop(device,"Handle"));
var snapshot=await ReadAsync(client,"SnapshotAsync",handle);
Check(Prop(snapshot,"Bulk") is byte[] {Length:5920} bulk&&bulk[0]==38,"V38 snapshot decode");
Check(Prop(snapshot,"Status") is byte[] {Length:39},"V38 meter snapshot decode");
object command(bool get,byte req,ushort index,byte[]? data=null,ushort address=0,ushort length=1) => Activator.CreateInstance(
    LinkType("LinkCmdRequest"),(ushort)0,handle,Enum.Parse(LinkType("LinkDirection"),get?"Get":"Set"),
    req,address,index,length,data)!;
var set=await ReadAsync(client,"CommandAsync",command(false,0x30,0x0702,new byte[]{1}));
Check(Convert.ToInt32(Prop(set,"Status"))==0,"Effect write failed");
var get=await ReadAsync(client,"CommandAsync",command(true,0x30,0x0702));
Check(Prop(get,"Payload") is byte[] {Length:1} value&&value[0]==1,"Effect write did not read back");
var band=await ReadAsync(client,"CommandAsync",command(true,0x23,0x0902,address:1,length:82));
Check(Prop(band,"Payload") is byte[] {Length:82} values&&values[0]==3&&values[1]==1,"Wrong Spectrum channel frame");
Console.WriteLine("Shipped Windows beta3 Link client: PIN, V38 inventory/snapshot, effect readback and per-channel Spectrum PASS");

sealed class HubFixtureSocket : WebSocket
{
    readonly Process peer;
    readonly Channel<(WebSocketMessageType Type,byte[] Bytes)> inbound=Channel.CreateUnbounded<(WebSocketMessageType,byte[])>();
    WebSocketState state=WebSocketState.Open;
    byte[]? fragment;
    int offset;
    int disposed;
    WebSocketMessageType fragmentType;
    public HubFixtureSocket(string executable)
    {
        var start=new ProcessStartInfo(Path.GetFullPath(executable),"--console-peer"){
            RedirectStandardInput=true,RedirectStandardOutput=true,UseShellExecute=false,CreateNoWindow=true};
        peer=Process.Start(start)??throw new InvalidOperationException("Cannot start C hub fixture");
    }
    public override WebSocketState State=>state;
    public override WebSocketCloseStatus? CloseStatus=>null;
    public override string? CloseStatusDescription=>null;
    public override string? SubProtocol=>null;
    public override async Task SendAsync(ArraySegment<byte> buffer,WebSocketMessageType type,bool end,CancellationToken token)
    {
        if(!end)throw new NotSupportedException("Client sent a partial message");
        Trace(">",type,buffer.AsSpan());
        await peer.StandardInput.WriteLineAsync((type==WebSocketMessageType.Binary?"B":"T")+Convert.ToHexString(buffer.AsSpan()));
        await peer.StandardInput.FlushAsync(token);
        for(;;)
        {
            var line=await peer.StandardOutput.ReadLineAsync(token)??throw new EndOfStreamException("C hub exited");
            if(line==".")break;
            var receivedType=line[0]=='B'?WebSocketMessageType.Binary:WebSocketMessageType.Text;
            var receivedBytes=Convert.FromHexString(line.AsSpan(1));
            Trace("<",receivedType,receivedBytes);
            await inbound.Writer.WriteAsync((receivedType,receivedBytes),token);
        }
    }
    static void Trace(string direction,WebSocketMessageType type,ReadOnlySpan<byte> bytes)
    {
        if(Environment.GetEnvironmentVariable("DSPI_CONSOLE_SMOKE_TRACE")!="1")return;
        if(type==WebSocketMessageType.Binary){Console.Error.WriteLine($"{direction} binary {bytes.Length}");return;}
        using var parsed=JsonDocument.Parse(bytes.ToArray());
        var root=parsed.RootElement;
        Console.Error.WriteLine($"{direction} {root.GetProperty("t")}"+
            (root.TryGetProperty("id",out var id)?$" id {id}":"")+
            (root.TryGetProperty("code",out var code)?$" {code}":""));
    }
    public override async Task<WebSocketReceiveResult> ReceiveAsync(ArraySegment<byte> buffer,CancellationToken token)
    {
        if(fragment is null){var message=await inbound.Reader.ReadAsync(token);fragment=message.Bytes;fragmentType=message.Type;offset=0;}
        var n=Math.Min(fragment.Length-offset,buffer.Count);
        fragment.AsSpan(offset,n).CopyTo(buffer.AsSpan());offset+=n;
        bool end=offset==fragment.Length;if(end)fragment=null;
        return new WebSocketReceiveResult(n,fragmentType,end);
    }
    public override void Abort(){state=WebSocketState.Aborted;inbound.Writer.TryComplete();}
    public override Task CloseOutputAsync(WebSocketCloseStatus status,string? description,CancellationToken token)
    {state=WebSocketState.CloseSent;return Task.CompletedTask;}
    public override Task CloseAsync(WebSocketCloseStatus status,string? description,CancellationToken token)
    {state=WebSocketState.Closed;return Task.CompletedTask;}
    public override void Dispose()
    {
        if(Interlocked.Exchange(ref disposed,1)!=0)return;
        Abort();peer.StandardInput.Close();
        if(!peer.WaitForExit(1000))peer.Kill();
        peer.Dispose();
    }
}
