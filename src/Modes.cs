using System;
using System.IO;
using System.Diagnostics;
using System.Security.AccessControl;
using System.Linq;
using System.Security.Principal;
using System.Runtime.InteropServices;
using System.Threading;
using System.Drawing;
using System.Windows.Forms;
using Microsoft.Win32;

partial class Setup
{
    static string localDir =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ExplorerFolderBytes");
    static string localExe = Path.Combine(localDir, "ExplorerFolderBytes.exe");
    const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
    const string ValueName = "ExplorerFolderBytes";
    static string command
    {
        get {
            return "\"" + localExe + "\" /standard";
        }
    }
    static bool elevated
    {
        get {
            using (var id = WindowsIdentity.GetCurrent()) return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
        }
    }
    static string sid
    {
        get {
            using (var id = WindowsIdentity.GetCurrent()) return id.User.Value;
        }
    }

    static void CheckLocal()
    {
        foreach (string path in new[] { localDir, localExe })
            if ((Directory.Exists(path) || File.Exists(path)) &&
                (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("Ссылка в пути установки. Операция отменена.");
        if (File.Exists(localExe) && !KnownClient(localExe))
            throw new IOException("Обнаружена другая версия в профиле. Используйте её удалятор.");
        using (var key = Registry.CurrentUser.OpenSubKey(RunKey))
        {
            object run = key == null ? null : key.GetValue(ValueName);
            if (run != null && !String.Equals(command, run as string, StringComparison.OrdinalIgnoreCase))
                throw new IOException("Имя автозапуска уже занято другой программой.");
        }
    }
    static bool StopLocal()
    {
        bool stopped = false;
        var processes = Process.GetProcessesByName("ExplorerFolderBytes");
        try
        {
            foreach (var p in processes)
            {
                string path;
                try
                {
                    path = p.MainModule.FileName;
                }
                catch
                {
                    continue;
                }
                if (!String.Equals(path, localExe, StringComparison.OrdinalIgnoreCase))
                    continue;
                string installed = Digest(localExe);
                string exit = ModernClient(installed) ? "/standard-exit" : "/exit";
                using (var stop = Process.Start(new ProcessStartInfo(localExe, exit) {
                    UseShellExecute = false
                })) if (!stop.WaitForExit(17000) ||
                        !p.WaitForExit(2000)) throw new IOException("Не удалось остановить обычный режим.");
                stopped = true;
            }
            return stopped;
        }
        finally
        {
            foreach (var p in processes) p.Dispose();
        }
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int GetClassName(IntPtr hwnd, System.Text.StringBuilder text, int length);
    delegate bool WindowVisitor(IntPtr hwnd, IntPtr data);
    [DllImport("user32.dll")]
    static extern bool EnumWindows(WindowVisitor visitor, IntPtr data);
    static IntPtr ClientWindow(string name, int processId)
    {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, data) =>
        {
            uint owner;
            if (GetWindowThreadProcessId(window, out owner) == 0 || owner != processId) return true;
            var text = new System.Text.StringBuilder(128);
            if (GetClassName(window, text, text.Capacity) == 0 || text.ToString() != name) return true;
            found = window;
            return false;
        }, IntPtr.Zero);
        return found;
    }
    [DllImport("user32.dll")]
    static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr w, IntPtr l,
                                             uint flags, uint timeout, out IntPtr result);

    static void StartLocal()
    {
        string installed = Digest(localExe);
        string windowClass = ModernClient(installed)
            ? "ExplorerFolderBytes.Standard" : "FolderSizesLocal_94D8A921";
        using (var app = Process.Start(new ProcessStartInfo(localExe, "/standard") {
            UseShellExecute = false, WorkingDirectory = localDir
        }))
        {
            var clock = Stopwatch.StartNew();
            while (clock.ElapsedMilliseconds < 4000)
            {
                if (app.WaitForExit(200))
                    throw new IOException("Обычный режим завершился при запуске. Код " + app.ExitCode);
                uint pid;
                IntPtr result;
                IntPtr window = ClientWindow(windowClass, app.Id);
                // WM_NULL confirms the new process is dispatching messages.
                if (window != IntPtr.Zero && GetWindowThreadProcessId(window, out pid) != 0 &&
                    pid == app.Id && SendMessageTimeout(window, 0, IntPtr.Zero, IntPtr.Zero,
                        2, 100, out result) != IntPtr.Zero && !app.HasExited)
                    return;
            }
            throw new IOException("Клиент не ответил за 4 секунды. PID " + app.Id);
        }
    }
    static string currentDrives = "";
    static bool SystemFiles()
    {
        try { return File.Exists(exe) || Backups(exe).Length != 0; }
        catch (UnauthorizedAccessException) { return Directory.Exists(dir); }
    }
    static bool HasSystemInstall()
    {
        try
        {
            Connect();
            dynamic index = FindTask(1);
            if (index != null)
            {
                dynamic actions = Own(Own(index.Definition).Actions);
                if (actions.Count == 1)
                {
                    dynamic action = Own(actions[1]);
                    string arguments = action.Arguments;
                    if (String.Equals((string)action.Path, exe, StringComparison.OrdinalIgnoreCase) &&
                        arguments != null && arguments.StartsWith(args[1] + " ", StringComparison.Ordinal) &&
                        ValidDrives(arguments.Substring(args[1].Length + 1)))
                        currentDrives = arguments.Substring(args[1].Length + 1);
                }
                return true;
            }
            return SystemFiles() || FindTask(0) != null;
        }
        catch (Exception e) when (e is UnauthorizedAccessException || e.HResult == unchecked((int)0x80070005))
        {
            return SystemFiles();
        }
    }
    static void Connect()
    {
        service = Own(Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service")));
        service.Connect();
        root = Own(service.GetFolder("\\"));
    }
    // The elevated helper keeps its transaction open while the user process starts.
    static bool SwitchToLocal()
    {
        string id = @"Local\EFB.Switch." + Guid.NewGuid().ToString("N");
        var acl = new EventWaitHandleSecurity();
        foreach (var principal in new[] { new SecurityIdentifier(sid),
                                         new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null) })
            acl.AddAccessRule(new EventWaitHandleAccessRule(principal, EventWaitHandleRights.FullControl,
                                                            AccessControlType.Allow));
        bool created;
        using (var ready = new EventWaitHandle(false, EventResetMode.AutoReset, id + ".ready", out created, acl))
        using (var ok = new EventWaitHandle(false, EventResetMode.AutoReset, id + ".ok", out created, acl))
        using (var fail = new EventWaitHandle(false, EventResetMode.AutoReset, id + ".fail", out created, acl))
        {
            return AdminAction("/remove-system", id, ready, ok, fail);
        }
    }
    static bool AdminAction(string op, string id = null, EventWaitHandle ready = null,
                            EventWaitHandle ok = null, EventWaitHandle fail = null)
    {
        var info =
            new ProcessStartInfo(Application.ExecutablePath, op + " " + sid + (op == "/install-system" ? " " + drives : id == null ? "" : " " + id)) { UseShellExecute = true, Verb = "runas" };
        try
        {
            using (var p = Process.Start(info))
            {
                if (ready != null)
                {
                    while (!ready.WaitOne(100)) if (p.HasExited) return false;
                    try { StartLocal(); ok.Set(); }
                    catch { fail.Set(); p.WaitForExit(); throw; }
                }
                p.WaitForExit();
                return p.ExitCode == 0;
            }
        }
        catch (System.ComponentModel.Win32Exception e)
        {
            if (e.NativeErrorCode == 1223)
                return false;
            throw;
        }
    }

#if !REMOVE
    static bool InstallWithProgress(bool advanced, bool system)
    {
        using (var dialog = new Form {
            Text = title, ControlBox = false, FormBorderStyle = FormBorderStyle.FixedDialog,
            StartPosition = FormStartPosition.CenterScreen, AutoSize = true,
            AutoSizeMode = AutoSizeMode.GrowAndShrink, Padding = new Padding(18)
        })
        {
            var panel = new TableLayoutPanel { ColumnCount = 1, AutoSize = true, Dock = DockStyle.Fill };
            panel.Controls.Add(new Label {
                Text = "Устанавливаем программу и проверяем запуск…", AutoSize = true
            });
            panel.Controls.Add(new ProgressBar {
                Style = ProgressBarStyle.Marquee, Dock = DockStyle.Fill, Margin = new Padding(3, 12, 3, 3)
            });
            dialog.Controls.Add(panel);
            bool success = false, finished = false;
            Exception failure = null;
            var worker = new Thread(() =>
            {
                try
                {
                    Payload();
                    success = ChangeLocal(!advanced, advanced ? "/install-system" : system ? "/remove-system" : null);
                }
                catch (Exception e) { failure = e; }
                finally
                {
                    try
                    {
                        if (!dialog.IsDisposed && dialog.IsHandleCreated)
                            dialog.BeginInvoke(new Action(() => { finished = true; dialog.Close(); }));
                    }
                    catch (InvalidOperationException) when (dialog.IsDisposed || !dialog.IsHandleCreated) { }
                }
            });
            worker.SetApartmentState(ApartmentState.STA);
            dialog.Shown += delegate { worker.Start(); };
            dialog.FormClosing += (sender, e) =>
            {
                if (!finished && e.CloseReason == CloseReason.UserClosing)
                    e.Cancel = true;
            };
            dialog.ShowDialog();
            worker.Join();
            if (failure != null) throw failure;
            return success;
        }
    }

    static DialogResult Choose(bool system)
    {
        using (var normal = new Font("Segoe UI", 10))
        using (var bold = new Font(normal, FontStyle.Bold))
        using (var heading = new Font("Segoe UI", 15, FontStyle.Bold))
        using (var box = new Form())
        {
            box.Text = title;
            box.Font = normal;
            box.StartPosition = FormStartPosition.CenterScreen;
            box.FormBorderStyle = FormBorderStyle.FixedDialog;
            box.MaximizeBox = false;
            box.MinimizeBox = false;
            box.AutoScaleMode = AutoScaleMode.Dpi;
            box.AutoScaleDimensions = new SizeF(96, 96);
            box.AutoSize = true;
            box.AutoSizeMode = AutoSizeMode.GrowAndShrink;
            box.BackColor = Color.White;
            var panel = new TableLayoutPanel {
                ColumnCount = 1, AutoSize = true, Padding = new Padding(16), Dock = DockStyle.Fill
            };
            box.Controls.Add(panel);
            Func<string, Label> label = text => new Label {
                Text = text, AutoSize = true, MaximumSize = new Size((int)Math.Round(520 * box.DeviceDpi / 96.0), 0), Margin = new Padding(4, 5, 4, 7)
            };
            var header = label("Для каких папок показывать размер?");
            header.Font = heading;
            panel.Controls.Add(header);
            var connected = DriveInfo.GetDrives()
                .Where(d => (d.DriveType == DriveType.Fixed || d.DriveType == DriveType.Removable) && d.IsReady)
                .Select(d => d.Name[0]).OrderBy(c => c).ToArray();
            bool missing = currentDrives.Except(connected).Any();
            panel.Controls.Add(label(system
                ? currentDrives.Length == 0 ? "Системная установка. Не удалось прочитать выбор дисков. Выберите их заново."
                    : missing ? "Расширенный режим. При сохранении отключённые диски будут исключены."
                    : "Сейчас включён расширенный режим."
                : File.Exists(localExe) ? "Сейчас включён обычный режим."
                    : "Для просмотра размеров выберите «Вид» → «Таблица» в Проводнике."));
            var standard = new RadioButton {
                Text = "Только доступные мне папки (рекомендуется)", Font = bold,
                Checked = !system, AutoSize = true
            };
            panel.Controls.Add(standard);
            panel.Controls.Add(label("Клиент проверяет папки в активном окне с вашими правами."));
            var advanced = new RadioButton {
                Text = "Также показывать размер защищённых папок", Font = bold,
                Checked = system, AutoSize = true
            };
            panel.Controls.Add(advanced);
            panel.Controls.Add(label("Отметьте буквы для фоновой проверки. Выбор действует и для других носителей с этими буквами."));
            var disks = new TableLayoutPanel { ColumnCount = 9, AutoSize = true };
            foreach (char c in connected)
                disks.Controls.Add(new CheckBox {
                    Text = c + ":", AutoSize = true, Checked = currentDrives.Contains(c)
                });
            if (connected.Length == 0)
                disks.Controls.Add(label("Нет доступных локальных и съёмных дисков."));
            panel.Controls.Add(disks);
            var note = label("");
            note.ForeColor = Color.FromArgb(22, 69, 121);
            note.BackColor = Color.FromArgb(237, 245, 255);
            note.Padding = new Padding(8);
            panel.Controls.Add(note);
            var buttons = new FlowLayoutPanel { AutoSize = true, Anchor = AnchorStyles.Right };
            var ok = new Button { Text = "Установить", AutoSize = true, DialogResult = DialogResult.OK };
            var cancel = new Button { Text = "Отмена", AutoSize = true, DialogResult = DialogResult.Cancel };
            buttons.Controls.AddRange(new Control[] { ok, cancel });
            panel.Controls.Add(buttons);
            Action refresh = delegate
            {
                disks.Enabled = advanced.Checked;
                note.Text =
                    advanced.Checked ? "Для установки нужен профиль администратора. Подтвердите запрос Windows под этой же учётной записью. При входе проверка получит повышенные права."
                    : system ? "Windows один раз попросит разрешение администратора, чтобы отключить проверку защищённых папок."
                             : "Для установки и работы права администратора не нужны.";
            };
            advanced.CheckedChanged += delegate
            {
                refresh();
            };
            ok.Click += delegate
            {
                if (!advanced.Checked) return;
                drives = new string(disks.Controls.OfType<CheckBox>().Where(d => d.Checked).Select(d => d.Text[0]).ToArray());
                if (ValidDrives(drives) && drives.All(c => new DriveInfo(c.ToString()).IsReady)) return;
                box.DialogResult = DialogResult.None;
                MessageBox.Show(box, "Отметьте хотя бы один подключённый диск.", title);
            };
            refresh();
            box.AcceptButton = ok;
            box.CancelButton = cancel;
            if (box.ShowDialog() != DialogResult.OK)
                return DialogResult.Cancel;
            return advanced.Checked ? DialogResult.Yes : DialogResult.No;
        }
    }
#endif
    // Keep profile operations in the unelevated parent, including rollback on UAC cancellation.
    static bool ChangeLocal(bool standard, string systemAction)
    {
        CheckLocal();
        bool had = File.Exists(localExe), moved = false, placed = false;
        string staged = localExe + Guid.NewGuid().ToString("N"), backup = staged + ".old";
        using (var key = Registry.CurrentUser.CreateSubKey(RunKey))
        {
            object original = key.GetValue(ValueName, null, RegistryValueOptions.DoNotExpandEnvironmentNames);
            bool registered = original != null;
            var kind = registered ? key.GetValueKind(ValueName) : RegistryValueKind.String;
            bool committed = false, stopped = false;
            Exception failure = null;
            try
            {
#if !REMOVE
                if (standard)
                {
                    Directory.CreateDirectory(localDir);
                    Stage(staged);
                }
#endif
                if (had)
                {
                    stopped = StopLocal();
                    RetryFile(() => File.Move(localExe, backup));
                    moved = true;
                }
                if (standard)
                {
                    File.Move(staged, localExe);
                    placed = true;
                    key.SetValue(ValueName, command);
                    if (systemAction == null) StartLocal();
                    else if (!SwitchToLocal()) return false;
                }
                else
                {
                    if (registered) key.DeleteValue(ValueName);
                    if (systemAction != null && !AdminAction(systemAction)) return false;
                }
                committed = true;
                CleanupBackups(localExe);
                return true;
            }
            catch (Exception error)
            {
                failure = error;
                throw;
            }
            finally
            {
                var recovery = new Recovery();
                if (!committed)
                {
                    if (placed)
                    {
                        recovery.Try("Остановка клиента", () => StopLocal());
                        recovery.Try("Удаление " + localExe, () => RetryFile(() => File.Delete(localExe)));
                    }
                    bool restored = !moved || recovery.Try("Возврат " + backup + " в " + localExe,
                        () => RetryFile(() => File.Move(backup, localExe)));
                    if (registered) recovery.Try("Возврат автозапуска", () => key.SetValue(ValueName, original, kind));
                    else if (placed) recovery.Try("Отмена автозапуска", () => key.DeleteValue(ValueName, false));
                    if (stopped && restored) recovery.Try("Повторный запуск клиента", StartLocal);
                }
                if (File.Exists(staged)) recovery.Try("Удаление " + staged, () => File.Delete(staged));
                recovery.Report(failure);
                CleanDirectory(localDir);
            }
        }
    }
    [STAThread]
    static int Main(string[] argv)
    {
        Application.EnableVisualStyles();
        try { return RunExclusive(argv); }
        catch (UnauthorizedAccessException)
        {
            MessageBox.Show("Нет доступа к блокировке установки.", title, MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }
    static int RunExclusive(string[] argv)
    {
        bool first;
        var acl = new MutexSecurity();
        var principal = argv.Length == 0 ? new SecurityIdentifier(sid) :
                        new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
        acl.AddAccessRule(new MutexAccessRule(principal, MutexRights.FullControl, AccessControlType.Allow));
        using (var operation = new Mutex(false, @"Local\ExplorerFolderBytes.Setup." +
                                          (argv.Length == 0 ? "UI." + sid : "Admin"), out first, acl))
        {
            if (!first) return 2;
            return Execute(argv);
        }
    }
    static int Execute(string[] argv)
    {
        try
        {
            if (argv.Length != 0)
            {
                if (argv.Length < 2 || !elevated || (argv[0] != "/remove-system" && argv[1] != sid))
                    throw new Exception("Подтвердите запрос под той же учётной записью администратора.");
                Connect();
                if ((argv.Length == 2 || argv.Length == 3) && argv[0] == "/remove-system")
                {
                    targetSid = new SecurityIdentifier(argv[1]).Value;
                    if (argv.Length == 3)
                    {
                        const string prefix = @"Local\EFB.Switch.";
                        Guid token;
                        if (!argv[2].StartsWith(prefix, StringComparison.Ordinal) ||
                            !Guid.TryParseExact(argv[2].Substring(prefix.Length), "N", out token)) return 1;
                        switchId = argv[2];
                    }
                    ChangeSystem(false);
                    return 0;
                }
#if !REMOVE
                if (argv.Length == 3 && argv[0] == "/install-system" && ValidDrives(argv[2]))
                {
                    drives = argv[2];
                    ChangeSystem(true);
                    return 0;
                }
#endif
                return 1;
            }
            if (elevated)
                throw new Exception("Запустите файл обычным двойным щелчком без повышения прав.");
            bool system = HasSystemInstall();
            string message;
#if REMOVE
            if (MessageBox.Show("Удалить Explorer Folder Bytes и его автозапуск?", title, MessageBoxButtons.YesNo,
                                MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes)
                return 0;
            if (!ChangeLocal(false, system ? "/remove-system" : null))
                return 2;
            message = "Программа удалена. Нажмите F5 в Проводнике.";
#else
            var mode = Choose(system);
            if (mode == DialogResult.Cancel)
                return 0;
            if (!InstallWithProgress(mode == DialogResult.Yes, system)) return 2;
            message = mode == DialogResult.Yes ? "Подсчёт защищённых папок включён."
                : "Размеры доступных папок появятся в Проводнике. Выберите «Вид» → «Таблица».";
#endif
            MessageBox.Show(message, title, MessageBoxButtons.OK, MessageBoxIcon.Information);
            return 0;
        }
        catch (Exception e)
        {
            MessageBox.Show(e.Message, title, MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
        finally
        {
            while (objects.Count != 0) Marshal.ReleaseComObject(objects.Pop());
        }
    }
}
