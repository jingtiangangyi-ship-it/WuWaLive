using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using WwPoser.Compat;

namespace WwPoser.ScenePlayback
{
    // Studio owns every actor. This helper only borrows a specific live cast.
    public static class ManagedBridge
    {
        static string session;
        static readonly List<object[]> leases=new List<object[]>();
        static string[] rows;
        static bool shown,exported;
        static string DirectoryName(){return Environment.GetEnvironmentVariable("WWPOSER_OWNED_SESSION_DIR");}
        static void Require(bool value,string reason){if(!value)throw new InvalidOperationException(reason);}
        static void Current(){Require(session!=null&&DirectoryName()==session,"Studio session changed");}
        public static void VerifyCompatibilityId(){
            string expected=Environment.GetEnvironmentVariable("WWPOSER_EXPECTED_COMPATIBILITY_ID");Require(expected==GameCompat.CompatibilityId||expected=="wuwa-4.0.0-global-v2:dca69df40323ba39769dc7ddcc2d8cbb7f432d8987d7efef867d1732cdd8d939","Compatibility mismatch");
        }
        public static void BindSession(){
            VerifyCompatibilityId();
            string next=DirectoryName();
            Require(!String.IsNullOrEmpty(next)&&File.Exists(Path.Combine(next,"wuwalive_body36.flag")),"Studio marker missing");
            if(session==next)return;
            Require(leases.Count==0,"Previous Studio cast still held");
            session=next;rows=null;shown=exported=false;
        }
        public static void BeginTarget(){
            Current();
            rows=File.ReadAllLines(Path.Combine(session,"actors.tsv"));
            Require(rows.Length>=1&&rows.Length<=6,"Invalid Studio cast size");
        }
        static void Acquire(){
            var get=AppDomain.CurrentDomain.GetData("WuWaLive.StudioCast.37") as Func<int,object[]>;
            Require(get!=null,"Waiting for Studio");
            bool ok=false;
            try{
                for(int i=0;i<rows.Length;i++){
                    var c=rows[i].Split('\t');
                    Require(c.Length==16&&int.Parse(c[0])==i+1&&c[9]!="mesh_parts","Invalid slot");
                    var actor=get(i);
                    Require(actor!=null,"Studio slot unavailable");
                    leases.Add(actor);
                    Require((int)actor[0]==int.Parse(c[1])&&((string)actor[1]).EndsWith("."+c[6],StringComparison.OrdinalIgnoreCase),"Studio model changed");
                    var ids=(long[])actor[2];
                    Require(ids.Length==7&&Array.IndexOf(ids,0L)<0,"Incomplete graph");
                    for(int j=0;j<i;j++){
                        var prev=(long[])leases[j][2];
                        Require(prev[0]!=ids[0]&&prev[1]!=ids[1]&&prev[4]!=ids[4]&&prev[5]==ids[5]&&prev[6]==ids[6],"Inconsistent cast");
                    }
                }
                MaintainStage();ok=true;
            }finally{if(!ok)Stop();}
        }
        static string Hex(long value){return "\"0x"+value.ToString("x",CultureInfo.InvariantCulture)+"\"";}
        public static void CheckLoaded(){
            Current();
            if(leases.Count==0)Acquire();
            MaintainStage();
            if(!shown||exported)return;
            var first=(long[])leases[0][2];
            var json=new StringBuilder("{\"schema\":2,\"status\":\"owned_mmd_graph_exported\",\"player_pawn\":");
            json.Append(Hex(first[5])).Append(",\"player_controller\":").Append(Hex(first[6])).Append(",\"actors\":[");
            for(int i=0;i<leases.Count;i++){
                if(i>0)json.Append(',');
                var a=(long[])leases[i][2];
                json.Append("{\"slot\":").Append(i+1).Append(",\"ownership\":\"studio\",\"form_id\":\"default\",\"form_strategy\":\"role_skin\",\"actor\":").Append(Hex(a[0]))
                    .Append(",\"mesh\":").Append(Hex(a[1])).Append(",\"asset\":").Append(Hex(a[2])).Append(",\"skeleton\":").Append(Hex(a[3]))
                    .Append(",\"main_anim\":").Append(Hex(a[4])).Append(",\"form_children\":[]}");
            }
            File.WriteAllText(Path.Combine(session,"owned_mmd_graph.json"),json.Append("]}").ToString(),new UTF8Encoding(false));
            exported=true;
        }
        public static void MaintainStage(){
            Current();
            Require(rows!=null&&leases.Count==rows.Length,"Incomplete cast");
            foreach(var actor in leases)Require(((Func<bool>)actor[3])(),"Expired Studio lease");
        }
        public static void ShowAtLocal(){MaintainStage();shown=true;}
        public static void Stop(){
            Current();
            while(leases.Count!=0){
                int last=leases.Count-1;
                ((Action)leases[last][4])();
                leases.RemoveAt(last);
            }
            shown=false;
        }
        public static void CheckReleased(){Current();Require(leases.Count==0,"Studio still held");}
    }
}
