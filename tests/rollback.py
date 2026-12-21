from pathlib import Path
import os
import subprocess
import tempfile
import shutil

repo = Path(__file__).resolve().parents[1]
source = repo / 'src'
payload = repo / 'ExplorerFolderBytes-1.2-Win11-x64'
compiler = Path(os.environ['VS']) / 'MSBuild/Current/Bin/Roslyn/csc.exe'


def replace_section(text, first, last, replacement):
    start = text.index(first)
    return text[:start] + replacement + text[text.index(last, start):]


# Compile the production transaction with Scheduler calls replaced by in-memory
# tasks. The injected startup failure exercises the real catch and file rollback.
setup = (source / 'Setup.cs').read_text(encoding='utf-8')
setup = replace_section(setup, '    static dynamic TaskAt', '    static void StopTask', '''
    static dynamic TaskAt(int i) { return ((Scheduler)root).Tasks[i]; }
    static void Register(int i)
    {
        ((Scheduler)root).Tasks[i] = new Job { Xml = "new", State = 3 };
    }
    static void RunTask(int i)
    {
        Job task = ((Scheduler)root).Tasks[i];
        if (i == 1 && task.Xml == "new") throw new IOException("injected");
        task.State = 4;
    }
''')
setup = replace_section(setup, '    static bool StopDetachedClient', '    static void CleanDirectory', '''
    static bool StopDetachedClient() { return false; }
    static void WaitForShutdown() { }
    static void VerifyTasks() { }
''')
setup += r'''
class Job
{
    public string Xml;
    public int State;
    public void Stop(int flags) { State = 3; }
}
class Scheduler
{
    public Job[] Tasks = { new Job { Xml = "client", State = 4 }, new Job { Xml = "index", State = 4 } };
    static int Index(string name) { return name.EndsWith("Index") ? 1 : 0; }
    public void DeleteTask(string name, int flags) { Tasks[Index(name)] = null; }
    public object RegisterTask(string name, string xml, int flags, string user, object password,
                               int type, object acl)
    {
        return Tasks[Index(name)] = new Job { Xml = xml, State = 3 };
    }
}
partial class Setup
{
    public static void TestRollback()
    {
        dir = Path.GetFullPath("installed");
        Directory.CreateDirectory(dir);
        exe = Path.Combine(dir, "ExplorerFolderBytes.exe");
        File.Copy(Payload(), exe);
        var scheduler = new Scheduler();
        root = scheduler;
        try
        {
            ChangeSystem(true);
            throw new Exception("Startup failpoint was not reached");
        }
        catch (IOException e) when (e.Message == "injected") { }
        if (Digest(exe) != hash || Backups(exe).Length != 0 ||
            Directory.GetFiles(dir).Length != 1 || scheduler.Tasks.Any(t => t.State != 4) ||
            scheduler.Tasks[0].Xml != "client" || scheduler.Tasks[1].Xml != "index")
            throw new Exception("Rollback did not restore files and task XML");

        string backup = exe + Guid.NewGuid().ToString("N") + ".old";
        File.Copy(exe, backup);
        using (File.Open(backup, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            CleanupBackups(exe);
            if (!File.Exists(backup)) throw new Exception("Locked backup unexpectedly removed");
        }
        CleanupBackups(exe);
        if (File.Exists(backup)) throw new Exception("Recognized backup not removed");
        Console.WriteLine("Installer rollback and backup cleanup verified");
    }
}
class Entry { static void Main() { Setup.TestRollback(); } }
'''

with tempfile.TemporaryDirectory(prefix='efb-audit-') as name:
    work = Path(name)
    (work / 'Setup.cs').write_text(setup, encoding='utf-8')
    for file in ('ExplorerFolderBytes.exe', 'SHA256SUMS.txt'):
        shutil.copyfile(payload / file, work / file)
    subprocess.run([compiler, '/nologo', '/warnaserror+', '/codepage:65001', '/platform:x64',
                    '/main:Entry', '/out:rollback.exe', 'Setup.cs', source / 'Modes.cs',
                    source / 'BuildInfo.cs'], cwd=work, check=True)
    subprocess.run([work / 'rollback.exe'], cwd=work, check=True)
