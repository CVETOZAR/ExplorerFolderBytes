using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Windows.Forms;
using System.Threading;
using System.Runtime.InteropServices;
[assembly:AssemblyVersion("1.1.0.0")]
[assembly:AssemblyFileVersion("1.1.0.0")]
[assembly:AssemblyCompany("CVETOZAR")]
[assembly:AssemblyCopyright("Copyright (C) 2026 CVETOZAR")]
[assembly:AssemblyProduct("Explorer Folder Bytes")]
#if REMOVE
[assembly:AssemblyDescription("Удаление программы и автозапуска")]
[assembly:AssemblyTitle("Удаление Explorer Folder Bytes")]
#else
[assembly:AssemblyDescription("Установка и выбор режима подсчёта размеров папок")]
[assembly:AssemblyTitle("Установка Explorer Folder Bytes")]
#endif
partial class Setup
{
    const string title = "Explorer Folder Bytes 1.1";
    static string dir =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "ExplorerFolderBytes");
    static string exe = Path.Combine(dir, "ExplorerFolderBytes.exe");
    static string[] names = { "ExplorerFolderBytes - Explorer", "ExplorerFolderBytes - Index" };
    static string[] args = { "/login-client", "/login-index" };
    static string account { get { using (var id = WindowsIdentity.GetCurrent()) return id.Name; } }
    static string drives = "";
    const string priorClient = "765236A23A71DD0091CDF1FD488A3E9DF86593DF402B91A99FCE84EBAA70B48C";
    const string release111 = "F95886A5E7E30C6E0753FA079E6527F4A38578BE70BA94097A2DE24466D17D73";
    const string release110 = "C0E0618B5B63875817174C146CE8E568F710E85C94F8CD86CD9E8FDB4FA54F3E";
    static bool ValidDrives(string letters)
    {
        return !String.IsNullOrEmpty(letters) && letters.Length <= 26 &&
               letters.All(c => c >= 'A' && c <= 'Z') && letters.Distinct().Count() == letters.Length;
    }
    static string Digest(string path)
    {
        using (var sha = SHA256.Create())
        using (var f = File.OpenRead(path))
            return BitConverter.ToString(sha.ComputeHash(f)).Replace("-", "");
    }
#if !REMOVE
    static string Payload()
    {
        string folder = AppDomain.CurrentDomain.BaseDirectory;
        string file = Path.Combine(folder, "ExplorerFolderBytes.exe");
        string sums = Path.Combine(folder, "SHA256SUMS.txt");
        if (!File.Exists(file) || !File.Exists(sums))
            throw new IOException("Распакуйте весь ZIP в одну папку. Нужны ExplorerFolderBytes.exe и SHA256SUMS.txt.");
        var entries = File.ReadAllLines(sums).Where(line =>
            line.EndsWith("  ExplorerFolderBytes.exe", StringComparison.OrdinalIgnoreCase)).ToArray();
        if (entries.Length != 1 || !String.Equals(entries[0], hash + "  ExplorerFolderBytes.exe",
                StringComparison.OrdinalIgnoreCase) || Digest(file) != hash)
            throw new IOException("Не совпадает SHA-256 клиента. Установка отменена.");
        return file;
    }
    static void Stage(string path)
    {
        File.Copy(Payload(), path, true);
        if (Digest(path) != hash)
            throw new IOException("Ошибка SHA-256 после копирования.");
    }
#endif
    // Keep every scheduler RCW until the operation ends, then release in reverse order.
    static readonly System.Collections.Generic.Stack<object> objects = new System.Collections.Generic.Stack<object>();
    static dynamic Own(object value)
    {
        if (value != null && Marshal.IsComObject(value)) objects.Push(value);
        return value;
    }
    static dynamic root, service;
    const string firstRelease = "0B9EE83E965BF3DF20BCF4C70A2F2F5B534EF30EA05257318E7DEA8CF042603D";
    static string hash = BuildInfo.Sha256;
    static string legacy = "208BD0036FE9954122073B7F8684C5B69A7E4C7BB71BA793D7684AD7840D49FD";
    static string previous = "D69F679564986985318DA9A2577266ED0464D895A9D76A38AD6524E5755F8947";
    const string previewClient = "D379825E3F1D804FA344F3D44D69BCFC9A3AFEC5453F3784003B2DEBC321575C";
    const string passClient = "5DF6CA3ACDDFEAE88D1DC1589C74A5199C3E1371AF35FF216B2F759496CAFCEC";
    const string fallbackClient = "13083B535C6B025C9138C67961598AFA7D5B82DF2038C2D6F8B72242B6036379";
    const string channelClient = "05C890ECEF71AD4BBFDABAAD018AC7D40403F082E27F10B9F7CC251D0EC9211C";
    const string restartClient = "019D2C96759A2241A15FBAE60F82C12B20F92EF2858782AC015E4D0EEBB40B70";
    const string stableClient = "5245E93E5B9CD4D424B6010EC9A384C45AB9EE2498C8CC0AF16F7F1CE600B4B6";
    const string scrollClient = "47667165A2E95195DFE8F9CFF550BF92CBFBD940CA8BCF5EF0E1A7F5B34B3B8C";
    const string auditClient = "AF44C51E7D5F935519861427F517A1F286DC5141B524622316AAB3D4B295372F";
    const string published = "337AA16846A14DCFA861C5AC3944257E702338F7ADB58F213A88E5D7543AB59E";
    static bool KnownClient(string path)
    {
        return (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0 &&
            new[] { hash, previewClient, passClient, fallbackClient, channelClient, restartClient, stableClient, scrollClient, auditClient, published, priorClient, release111, release110, firstRelease, legacy, previous }
                .Contains(Digest(path));
    }
    static bool ModernClient(string value)
    {
        return value == hash || value == previewClient || value == passClient || value == fallbackClient || value == channelClient || value == restartClient || value == stableClient || value == scrollClient || value == auditClient || value == published || value == priorClient || value == release111;
    }
    static string[] Backups(string path)
    {
        string folder = Path.GetDirectoryName(path);
        if (!Directory.Exists(folder) || (File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0)
            return new string[0];
        return Directory.GetFiles(folder, Path.GetFileName(path) + "*.old").Where(file =>
        {
            Guid id;
            return file.Length == path.Length + 36 && file.EndsWith(".old", StringComparison.OrdinalIgnoreCase) &&
                   Guid.TryParseExact(file.Substring(path.Length, 32), "N", out id);
        }).ToArray();
    }
    // Only delete known backups after commit or during explicit removal.
    static void CleanupBackups(string path)
    {
        try
        {
            foreach (string file in Backups(path))
            {
                try { if (KnownClient(file)) File.Delete(file); }
                catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
            }
        }
        catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { }
    }
    static void Check()
    {
        if (Directory.Exists(dir) && (File.GetAttributes(dir) & FileAttributes.ReparsePoint) != 0)
            throw new Exception("Путь установки содержит ссылку.");
        if (File.Exists(exe) && !KnownClient(exe))
            throw new IOException("Неизвестный файл в папке установки.");
    }
    static string targetSid;
    static string TaskSid(string user)
    {
        if (String.IsNullOrEmpty(user)) throw new IOException("Не указан владелец задачи.");
        if (user.StartsWith("S-1-", StringComparison.OrdinalIgnoreCase))
            return new SecurityIdentifier(user).Value;
        try
        {
            try { return new NTAccount(user).Translate(typeof(SecurityIdentifier)).Value; }
            catch (IdentityNotMappedException) when (!user.Contains("\\") && !user.Contains("@"))
            {
                // Task Scheduler may omit the computer name for a local principal.
                return new NTAccount(Environment.MachineName, user).Translate(typeof(SecurityIdentifier)).Value;
            }
        }
        catch (IdentityNotMappedException e)
        {
            throw new IOException("Не удалось определить владельца задачи. Операция отменена.", e);
        }
    }
    static dynamic FindTask(int i)
    {
        try
        {
            return Own(root.GetTask(names[i]));
        }
        catch (FileNotFoundException)
        {
            return null;
        }
        catch (COMException e)
        {
            if (e.HResult == unchecked((int)0x80070002))
                return null;
            throw;
        }
    }
    static dynamic TaskAt(int i)
    {
        dynamic t = FindTask(i);
        if (t == null) return null;
        dynamic def = Own(t.Definition);
        dynamic actions = Own(def.Actions), triggers = Own(def.Triggers), principal = Own(def.Principal);
        if (actions.Count != 1 || triggers.Count != 1)
            throw new Exception("Изменены действия или триггеры задачи.");
        dynamic action = Own(actions[1]), trigger = Own(triggers[1]);
        string arguments = action.Arguments;
        bool selected = i == 1 && arguments != null && arguments.StartsWith(args[1] + " ", StringComparison.Ordinal)
                        && ValidDrives(arguments.Substring(args[1].Length + 1));
        string owner = TaskSid((string)principal.UserId);
        if ((int)trigger.Type != 9 || (int)principal.RunLevel != i || (int)principal.LogonType != 3 ||
            owner != (targetSid ?? sid) || owner != TaskSid((string)trigger.UserId) ||
            !String.Equals((string)action.Path, exe, StringComparison.OrdinalIgnoreCase) ||
            (arguments != args[i] && !selected))
            throw new Exception("Параметры или владелец задач отличаются. Операция отменена.");
        return t;
    }
    static void Register(int i)
    {
        dynamic d = Own(service.NewTask(0));
        dynamic info = Own(d.RegistrationInfo), principal = Own(d.Principal), settings = Own(d.Settings);
        info.Description = title;
        principal.UserId = account;
        principal.LogonType = 3;
        principal.RunLevel = i;
        settings.DisallowStartIfOnBatteries = false;
        settings.StopIfGoingOnBatteries = false;
        settings.ExecutionTimeLimit = "PT0S";
        settings.MultipleInstances = 2;
        dynamic trigger = Own(Own(d.Triggers).Create(9));
        trigger.UserId = account;
        trigger.Enabled = true;
        dynamic action = Own(Own(d.Actions).Create(0));
        action.Path = exe;
        action.Arguments = args[i] + (i == 1 ? " " + drives : "");
        action.WorkingDirectory = dir;
        Own(root.RegisterTaskDefinition(names[i], d, 2, account, null, 3, null));
    }
    static void RunTask(int i)
    {
        var info = new System.Diagnostics.ProcessStartInfo(
            Path.Combine(Environment.SystemDirectory, "schtasks.exe"), "/Run /TN \"" + names[i] + "\"")
            { UseShellExecute = false, CreateNoWindow = true };
        using (var process = System.Diagnostics.Process.Start(info))
        {
            process.WaitForExit();
            if (process.ExitCode != 0) throw new IOException("Ошибка запуска " + names[i]);
        }
    }
    static void StopTask(dynamic task)
    {
        if (task.State != 4 && task.State != 2) return;
        task.Stop(0);
        for (int n = 0; n < 100; ++n)
        {
            Thread.Sleep(100);
            if (task.State != 4 && task.State != 2) return;
        }
        throw new IOException("Не удалось остановить задачу.");
    }
    // A manually restarted client owns the singleton even when its task is idle.
    static bool StopDetachedClient()
    {
        var processes = System.Diagnostics.Process.GetProcessesByName("ExplorerFolderBytes");
        try
        {
            foreach (var process in processes)
            {
                IntPtr window = ClientWindow("FolderSizesLocal_94D8A921", process.Id);
                if (window == IntPtr.Zero || process.HasExited) continue;
                try
                {
                    if (!String.Equals(process.MainModule.FileName, exe, StringComparison.OrdinalIgnoreCase))
                        continue;
                    uint pid;
                    if (GetWindowThreadProcessId(window, out pid) == 0 || pid != process.Id) continue;
                    IntPtr result;
                    const uint WM_CLOSE = 0x0010;
                    SendMessageTimeout(window, WM_CLOSE, IntPtr.Zero, IntPtr.Zero, 2, 1000, out result);
                    if (!process.WaitForExit(15000))
                        throw new IOException("Старый клиент не завершился. Закройте его и повторите установку.");
                    return true;
                }
                catch (InvalidOperationException) when (process.HasExited) { }
                catch (System.ComponentModel.Win32Exception e) when (e.NativeErrorCode == 5 || process.HasExited) { }
            }
            return false;
        }
        finally
        {
            foreach (var process in processes) process.Dispose();
        }
    }
    static void WaitForShutdown()
    {
        // Task state and window lifetime do not guarantee that the old instance has exited.
        foreach (string name in new[] { @"Local\FolderSizesLocal_94D8A921", @"Local\ExplorerFolderBytes.IndexReady" })
        {
            for (int attempt = 0; ; ++attempt)
            {
                Mutex previousInstance;
                if (!Mutex.TryOpenExisting(name, System.Security.AccessControl.MutexRights.ReadPermissions,
                                           out previousInstance)) break;
                previousInstance.Dispose();
                if (attempt >= 150)
                    throw new IOException("Предыдущий процесс не освободил блокировку " + name);
                Thread.Sleep(100);
            }
        }
    }
    static void VerifyTasks()
    {
        dynamic client = TaskAt(0), index = TaskAt(1);
        for (int n = 0; n < 60; ++n)
        {
            Thread.Sleep(250);
            Mutex signal = null;
            if (client.State == 4 && index.State == 4 &&
                Mutex.TryOpenExisting(@"Local\ExplorerFolderBytes.IndexReady", System.Security.AccessControl.MutexRights.ReadPermissions, out signal))
            {
                using (signal)
                {
                    var owner = (SecurityIdentifier)signal.GetAccessControl().GetOwner(typeof(SecurityIdentifier));
                    if (owner.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid)) return;
                    throw new IOException("Не удалось подтвердить владельца сигнала индексатора.");
                }
            }
        }
        if (client.State != 4 && client.LastTaskResult == 13)
            throw new IOException("Запуск заблокирован другим экземпляром клиента.");
        if (client.State != 4)
            throw new IOException("Клиент не запустился. Код задачи " + client.LastTaskResult);
        if (index.State != 4)
            throw new IOException("Индексатор не запустился. Код задачи " + index.LastTaskResult);
        throw new IOException("Клиент и индексатор запущены, но соединение не подтверждено за 15 секунд.");
    }
    static void CleanDirectory(string folder)
    {
        try
        {
            if (Directory.Exists(folder) && Directory.GetFileSystemEntries(folder).Length == 0)
                Directory.Delete(folder);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
    static void RetryFile(Action operation)
    {
        for (int attempt = 0; ; ++attempt)
        {
            try { operation(); return; }
            catch (IOException) when (attempt < 40) { Thread.Sleep(250); }
            catch (UnauthorizedAccessException) when (attempt < 40) { Thread.Sleep(250); }
        }
    }
    sealed class Recovery
    {
        readonly System.Collections.Generic.List<string> failures = new System.Collections.Generic.List<string>();

        public bool Try(string step, Action restore)
        {
            try { restore(); return true; }
            catch (Exception error)
            {
                failures.Add(step + " (0x" + error.HResult.ToString("X8") + ") " + error.Message);
                return false;
            }
        }

        public void Report(Exception cause)
        {
            if (failures.Count == 0) return;
            string reason = cause == null ? "Операция отменена." : cause.Message;
            throw new IOException(reason + Environment.NewLine + "Откат выполнен не полностью." +
                                  Environment.NewLine + String.Join(Environment.NewLine, failures), cause);
        }
    }
    static string switchId;
    static void AwaitLocalStart()
    {
        using (var ready = EventWaitHandle.OpenExisting(switchId + ".ready"))
        using (var ok = EventWaitHandle.OpenExisting(switchId + ".ok"))
        using (var fail = EventWaitHandle.OpenExisting(switchId + ".fail"))
        {
            ready.Set();
            if (WaitHandle.WaitAny(new WaitHandle[] { ok, fail }, 15000) != 0)
                throw new IOException("Запуск обычного режима не подтверждён.");
        }
    }
    static void ChangeSystem(bool install)
    {
        Check();
        bool had = File.Exists(exe);
        string[] xml = new string[2];
        bool[] running = new bool[2], dropped = new bool[2], created = new bool[2];
        dynamic[] tasks = { TaskAt(0), TaskAt(1) };
        for (int i = 0; i < 2; i++)
        {
            if (tasks[i] == null) continue;
            xml[i] = tasks[i].Xml;
            running[i] = tasks[i].State == 4 || tasks[i].State == 2;
        }
        if (install && !had && Directory.Exists(dir) && Directory.EnumerateFileSystemEntries(dir)
                .Except(Backups(exe).Where(KnownClient), StringComparer.OrdinalIgnoreCase).Any())
            throw new IOException("Папка установки занята.");
        string staged = exe + Guid.NewGuid().ToString("N"), backup = staged + ".old";
        bool moved = false, placed = false;
        try
        {
#if !REMOVE
            if (install)
            {
                Directory.CreateDirectory(dir);
                Stage(staged);
            }
#endif
            // Disconnect the client before stopping the pipe server.
            for (int i = 0; i < 2; ++i)
            {
                if (tasks[i] == null) continue;
                StopTask(tasks[i]);
                root.DeleteTask(names[i], 0);
                dropped[i] = true;
            }
            if (had)
            {
                if (StopDetachedClient() && tasks[0] != null) running[0] = true;
                WaitForShutdown();
                RetryFile(() => File.Move(exe, backup));
                moved = true;
            }
            if (install)
            {
                File.Move(staged, exe);
                placed = true;
                for (int i = 0; i < 2; ++i)
                {
                    Register(i);
                    created[i] = true;
                    RunTask(i);
                }
                VerifyTasks();
            }
            else if (switchId != null) AwaitLocalStart();
        }
        catch (Exception cause)
        {
            var recovery = new Recovery();
            for (int i = 0; i < 2; ++i)
            {
                if (!created[i]) continue;
                recovery.Try("Остановка " + names[i], () => StopTask(TaskAt(i)));
                recovery.Try("Удаление новой задачи " + names[i], () => root.DeleteTask(names[i], 0));
            }
            if (created[0] || created[1])
                recovery.Try("Ожидание остановки новых процессов", WaitForShutdown);
            if (placed)
                recovery.Try("Удаление " + exe, () => RetryFile(() => File.Delete(exe)));
            bool restored = !moved || recovery.Try("Возврат " + backup + " в " + exe,
                                                   () => RetryFile(() => File.Move(backup, exe)));
            bool[] available = { tasks[0] != null, tasks[1] != null };
            for (int i = 0; i < 2; ++i)
            {
                if (!dropped[i]) continue;
                available[i] = recovery.Try("Восстановление XML " + names[i],
                    () => Own(root.RegisterTask(names[i], xml[i], 2, targetSid ?? sid, null, 3, null)));
            }
            for (int i = 0; i < 2; ++i)
            {
                if (!had || !restored || !running[i] || !available[i]) continue;
                recovery.Try("Повторный запуск " + names[i], () =>
                {
                    if (TaskAt(i).State != 4) RunTask(i);
                });
            }
            if (File.Exists(staged)) recovery.Try("Удаление " + staged, () => File.Delete(staged));
            recovery.Report(cause);
            throw;
        }
        finally
        {
            CleanDirectory(dir);
        }
        CleanupBackups(exe);
        CleanDirectory(dir);
    }
}
