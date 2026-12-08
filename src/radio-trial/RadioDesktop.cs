using System;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Windows.Media.Control;
using Windows.Foundation;

internal static class RadioDesktop {
    const int Magic=0x53505231;
    const int Size=416;
    const int TextBytes=192;
    const int TrackOffset=32;
    const int ArtistOffset=224;
    static readonly object logLock=new object();
    static StreamWriter log;

    [DllImport("kernel32.dll")] static extern ulong GetTickCount64();

    static void Note(string message) {
        lock(logLock) {
            if(log!=null)log.WriteLine(DateTime.Now.ToString("HH:mm:ss.fff")+" "+message);
        }
    }

    static bool PlayingStation(MemoryMappedViewAccessor view, ulong now) {
        ulong tick=view.ReadUInt64(8);
        return view.ReadInt32(4)==1 && tick!=0 && tick<=now && now-tick<3000;
    }

    static void WriteText(MemoryMappedViewAccessor view,int offset,int lengthOffset,string value) {
        var raw=new byte[TextBytes];
        var chars=(value??"").ToCharArray();
        int consumed, bytes;
        bool complete;
        Encoding.UTF8.GetEncoder().Convert(chars,0,chars.Length,raw,0,TextBytes-1,true,
                                           out consumed,out bytes,out complete);
        view.WriteArray(offset,raw,0,bytes+1);
        view.Write(lengthOffset,bytes);
    }

    static void Publish(MemoryMappedViewAccessor view,string title,string artist) {
        int sequence=view.ReadInt32(16);
        view.Write(16,sequence+1);
        Thread.MemoryBarrier();
        WriteText(view,TrackOffset,20,title);
        WriteText(view,ArtistOffset,24,artist);
        Thread.MemoryBarrier();
        view.Write(16,sequence+2);
    }

    static bool Spotify(GlobalSystemMediaTransportControlsSession session) {
        string id=session.SourceAppUserModelId;
        return String.Equals(id,"Spotify",StringComparison.OrdinalIgnoreCase) ||
               String.Equals(id,"Spotify.exe",StringComparison.OrdinalIgnoreCase) ||
               id.StartsWith("SpotifyAB.SpotifyMusic_",StringComparison.OrdinalIgnoreCase) ||
               id.EndsWith(@"\Spotify.exe",StringComparison.OrdinalIgnoreCase);
    }

    // The pause flag is separate from the spatial audio and radio-selection state.
    static void WatchGamePause(MemoryMappedViewAccessor view, ManualResetEvent stop) {
        try {
            var request=GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsTask();
            if(!request.Wait(4000)) { Note("Spotify pause control initialization timed out.");return; }
            var manager=request.Result;
            GlobalSystemMediaTransportControlsSession owner=null;
            Task<bool> pendingPause=null;
            bool inMenu=false, sawPaused=false;
            int lastGameState=0;
            while(!stop.WaitOne(100)) {
                int gameState=view.ReadInt32(28);
                if(gameState!=lastGameState) {
                    Note(gameState==2 ? "Game pause/map opened." :
                         gameState==1 ? "Gameplay active." : "Game pause signal unavailable.");
                    lastGameState=gameState;
                }
                bool entered=gameState==2&&!inMenu;
                if(gameState!=0)inMenu=gameState==2;
                try {
                    if(pendingPause!=null) {
                        if(!pendingPause.IsCompleted)continue;
                        var completed=pendingPause;
                        pendingPause=null;
                        if(!completed.GetAwaiter().GetResult()) { owner=null;continue; }
                        Note("Spotify pause accepted.");
                    }

                    if(owner!=null) {
                        var current=manager.GetSessions().FirstOrDefault(Spotify);
                        if(!Object.Equals(current,owner)) { owner=null;continue; }
                        var status=owner.GetPlaybackInfo().PlaybackStatus;
                        if(status==GlobalSystemMediaTransportControlsSessionPlaybackStatus.Paused) {
                            sawPaused=true;
                            if(gameState==1) {
                                var resume=owner.TryPlayAsync().AsTask();
                                owner=null;
                                Note(resume.Wait(1000)&&resume.Result ? "Spotify resumed." :
                                                                       "Spotify resume was not confirmed.");
                            }
                        } else if(sawPaused || gameState==1) {
                            // A play/stop the user makes during the menu ends our ownership.
                            owner=null;
                        }
                        continue;
                    }

                    if(!entered)continue;
                    var session=manager.GetSessions().FirstOrDefault(Spotify);
                    if(session==null)continue;
                    var info=session.GetPlaybackInfo();
                    if(info.PlaybackStatus!=GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing||
                       !info.Controls.IsPauseEnabled)continue;
                    sawPaused=false;
                    pendingPause=session.TryPauseAsync().AsTask();
                    owner=session;
                } catch(Exception e) {
                    owner=null;
                    pendingPause=null;
                    Note("Spotify pause control failed: "+e.GetBaseException().Message);
                }
            }
        } catch(Exception e) { Note("Spotify pause control unavailable: "+e.GetBaseException().Message); }
    }

    static void TrackWatcher(string name, ManualResetEvent stop) {
        try {
            using(var map=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.ReadWrite))
            using(var view=map.CreateViewAccessor(0,Size,MemoryMappedFileAccess.ReadWrite))
            using(var changed=new AutoResetEvent(true)) {
                var request=GlobalSystemMediaTransportControlsSessionManager.RequestAsync().AsTask();
                if(!request.Wait(4000)) { Note("Spotify metadata initialization timed out.");return; }
                var manager=request.Result;
                GlobalSystemMediaTransportControlsSession observed=null;
                TypedEventHandler<GlobalSystemMediaTransportControlsSessionManager,SessionsChangedEventArgs> sessionsChanged =
                    (sender,args)=>Signal(changed);
                TypedEventHandler<GlobalSystemMediaTransportControlsSession,MediaPropertiesChangedEventArgs> mediaChanged =
                    (sender,args)=>Signal(changed);
                string lastTitle=null, lastArtist=null;
                bool hadError=false;
                manager.SessionsChanged+=sessionsChanged;
                try {
                    var signals=new WaitHandle[]{stop,changed};
                    while(WaitHandle.WaitAny(signals,5000)!=0) {
                        try {
                            var session=manager.GetSessions().FirstOrDefault(Spotify);
                            if(!Object.Equals(session,observed)) {
                                if(observed!=null)observed.MediaPropertiesChanged-=mediaChanged;
                                observed=null;
                                if(session!=null)session.MediaPropertiesChanged+=mediaChanged;
                                observed=session;
                            }
                            string title="",artist="";
                            if(observed!=null) {
                                var requestTrack=observed.TryGetMediaPropertiesAsync().AsTask();
                                if(!requestTrack.Wait(600))continue;
                                title=requestTrack.Result.Title;
                                artist=requestTrack.Result.Artist;
                            }
                            if(title!=lastTitle||artist!=lastArtist) {
                                Publish(view,title,artist);
                                lastTitle=title;lastArtist=artist;
                            }
                            hadError=false;
                        } catch(Exception e) {
                            if(!hadError)Note("Spotify metadata read failed: "+e.GetBaseException().Message);
                            hadError=true;
                        }
                    }
                } finally {
                    manager.SessionsChanged-=sessionsChanged;
                    if(observed!=null)observed.MediaPropertiesChanged-=mediaChanged;
                }
            }
        } catch(Exception e) { Note("Spotify metadata unavailable: "+e.GetBaseException().Message); }
    }

    static void Signal(EventWaitHandle changed) {
        try { changed.Set(); }
        catch(ObjectDisposedException) { }
    }

    static int SelfTest() {
        using(var map=MemoryMappedFile.CreateNew(null,Size))
        using(var view=map.CreateViewAccessor()) {
            view.Write(8,1000UL);
            view.Write(4,1);
            if(!PlayingStation(view,1050)||PlayingStation(view,4100))return 10;
            view.Write(4,0);
            if(PlayingStation(view,1050))return 11;
            Publish(view,"Canción ♪","Artista");
            int length=view.ReadInt32(20);
            var title=new byte[length+1];
            view.ReadArray(TrackOffset,title,0,title.Length);
            if(view.ReadInt32(16)!=2||view.ReadInt32(24)!=7||title[length]!=0||
                Encoding.UTF8.GetString(title,0,length)!="Canción ♪")return 12;
            Publish(view,new string('é',300),"");
            length=view.ReadInt32(20);
            title=new byte[length+1];
            view.ReadArray(TrackOffset,title,0,title.Length);
            if(length>=TextBytes||length%2!=0||title[length]!=0||view.ReadInt32(16)!=4)return 13;
        }
        return 0;
    }

    [MTAThread]
    static int Main(string[] args) {
        if(args.Length==1&&args[0]=="--self-test")return SelfTest();
        int pid;
        if(args.Length!=1||!Int32.TryParse(args[0],out pid)||pid<=0)return 2;
        string folder=AppDomain.CurrentDomain.BaseDirectory;
        string expected=Path.GetFullPath(Path.Combine(folder,"..","bin","larp.exe"));
        string name=@"Local\LarpSpotifyRadio-"+pid;
        try {
            using(var game=Process.GetProcessById(pid)) {
                if(!String.Equals(game.MainModule.FileName,expected,StringComparison.OrdinalIgnoreCase))return 3;
                using(var map=MemoryMappedFile.OpenExisting(name,MemoryMappedFileRights.Read))
                using(var view=map.CreateViewAccessor(0,Size,MemoryMappedFileAccess.Read))
                using(var output=new StreamWriter(Path.Combine(folder,"SpotifyRadioDesktop.log"),false)) {
                    if(view.ReadInt32(0)!=Magic)return 4;
                    log=output;
                    output.AutoFlush=true;
                    Note("Connected to LARP native radio station.");
                    var stop=new ManualResetEvent(false);
                    var metadata=new Thread(()=>TrackWatcher(name,stop));
                    metadata.IsBackground=true;
                    metadata.Start();
                    var pause=new Thread(()=>WatchGamePause(view,stop));
                    pause.IsBackground=true;
                    pause.Start();
                    try {
                        while(!game.WaitForExit(350)) {}
                        Note("LARP exited. Metadata watcher stopped.");
                    } finally {
                        stop.Set();
                        bool pauseStopped=pause.Join(1100);
                        if(metadata.Join(1000)&&pauseStopped)stop.Dispose();
                        lock(logLock){log=null;}
                    }
                }
            }
            return 0;
        } catch(Exception e) {
            Note("Spotify helper stopped: "+e.GetBaseException().Message);
            return 1;
        }
    }
}
