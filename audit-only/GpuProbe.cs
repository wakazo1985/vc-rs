using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

internal static class GpuProbe {
    [STAThread]
    static int Main(string[] args) {
        if (args.Length == 1 && args[0] == "--self-test") {
            return Quote(@"C:\RVC test\model") == "\"C:\\RVC test\\model\"" ? 0 : 1;
        }
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new ProbeForm());
        return 0;
    }
    internal static string Quote(string path) {
        return "\"" + path.TrimEnd('\\') + "\"";
    }
}
internal sealed class ProbeForm : Form {
    readonly Button start = new Button { Text = "RVCフォルダを選択してGPU検証", Dock = DockStyle.Top, Height = 46 };
    readonly TextBox status = new TextBox { Multiline=true, ReadOnly=true, ScrollBars=ScrollBars.Vertical, Dock=DockStyle.Fill };
    bool running;
    public ProbeForm() {
        Text = "工程07 GPU推論速度検査（検証専用）";
        Width=740; Height=420;
        Controls.Add(status); Controls.Add(start);
        status.Text = "Wave Linkを完全終了してから、既存のRVCフォルダを選択してください。\r\n設定やVSTは置き換えません。モデル原本の照合後、CUDAで4モデルを測定します。\r\n";
        start.Click += async (sender,e) => await RunProbe();
        FormClosing += (sender,e) => { if(running) { e.Cancel=true; MessageBox.Show("検証が終了するまで画面を閉じないでください。"); } };
    }
    async Task RunProbe() {
        string root;
        using(var dialog = new FolderBrowserDialog { Description="既存のRVCフォルダ（runtime、models、assetsを含む）を選択" }) {
            if(dialog.ShowDialog(this)!=DialogResult.OK) return;
            root=dialog.SelectedPath;
        }
        if(!File.Exists(Path.Combine(root,"runtime","python.exe")) && Directory.Exists(Path.Combine(root,"RVC"))) root=Path.Combine(root,"RVC");
        var python=Path.Combine(root,"runtime","python.exe");
        if(!File.Exists(python)) { MessageBox.Show("runtime\\python.exe がありません。RVCフォルダを確認してください。");return; }
        string dir=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"RVCStage07Audit",DateTime.Now.ToString("yyyyMMdd-HHmmss-fff"));
        running=true; start.Enabled=false;
        try {
            Directory.CreateDirectory(dir);
            string script=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"local_gpu_probe.py");
            var info=new ProcessStartInfo {
                FileName=python, Arguments="-I -B "+GpuProbe.Quote(script)+" "+GpuProbe.Quote(root)+" "+GpuProbe.Quote(dir),
                WorkingDirectory=root, UseShellExecute=false, CreateNoWindow=true,
                RedirectStandardOutput=true, RedirectStandardError=true,
                StandardOutputEncoding=Encoding.UTF8, StandardErrorEncoding=Encoding.UTF8
            };
            info.EnvironmentVariables["PYTHONUTF8"]="1";
            using(var process=new Process {StartInfo=info}) {
                process.Start();
                var stdout=process.StandardOutput.ReadToEndAsync();
                var stderr=process.StandardError.ReadToEndAsync();
                await Task.Run(() => process.WaitForExit());
                string report=(await stdout)+"\r\n"+(await stderr);
                File.WriteAllText(Path.Combine(dir,"gpu-check.log"),report,Encoding.UTF8);
                status.Text=report+"\r\n終了コード: "+process.ExitCode+"\r\n検証ログ: "+dir;
                if(process.ExitCode==0) MessageBox.Show("GPU推論速度の検査が完了しました。VST連続性の合格とは別です。");
                else MessageBox.Show("GPU検証不合格または実行不能。gpu-check.logを確認してください。");
            }
        } catch(Exception ex) {
            status.Text=ex.ToString()+"\r\n保存先: "+dir;
            if(Directory.Exists(dir)) File.WriteAllText(Path.Combine(dir,"gpu-check.log"),status.Text,Encoding.UTF8);
        } finally {running=false;start.Enabled=true;}
    }
}
