using System;
using System.IO;
using System.Diagnostics;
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
        if (File.Exists(localExe))
        {
            string value = Digest(localExe);
            if (value != hash && value != firstRelease && value != release110 && value != release111 && value != priorClient)
                throw new IOException("Обнаружена другая версия в профиле. Используйте её удалятор.");
        }
        using (var key = Registry.CurrentUser.OpenSubKey(
                   RunKey)) if (key != null && key.GetValue(ValueName) != null &&
                                !command.Equals(key.GetValue(
                                    ValueName))) throw new IOException("Имя автозапуска уже занято другой программой.");
    }
    static void StopLocal()
    {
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
                string exit = installed == hash || installed == release111 || installed == priorClient ? "/standard-exit" : "/exit";
                using (var stop = Process.Start(new ProcessStartInfo(localExe, exit) {
                    UseShellExecute = false
                })) if (!stop.WaitForExit(17000) ||
                        !p.WaitForExit(2000)) throw new IOException("Не удалось остановить обычный режим.");
            }
        }
        finally
        {
            foreach (var p in processes) p.Dispose();
        }
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindow(string className, string title);
    [DllImport("user32.dll")]
    static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr w, IntPtr l,
                                             uint flags, uint timeout, out IntPtr result);

    static void StartLocal()
    {
        string installed = Digest(localExe);
        string windowClass = installed == hash || installed == release111 || installed == priorClient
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
                IntPtr window = FindWindow(windowClass, null);
                // WM_NULL confirms the new process is dispatching messages.
                if (window != IntPtr.Zero && GetWindowThreadProcessId(window, out pid) != 0 &&
                    pid == app.Id && SendMessageTimeout(window, 0, IntPtr.Zero, IntPtr.Zero,
                        2, 100, out result) != IntPtr.Zero && !app.HasExited)
                    return;
            }
            throw new IOException("Клиент не ответил за 4 секунды. PID " + app.Id);
        }
    }
    static bool HasSystemInstall()
    {
        if (File.Exists(exe)) return true;
        Connect();
        return FindTask(0) != null || FindTask(1) != null ||
               (Directory.Exists(dir) && !Directory.EnumerateFileSystemEntries(dir).Any());
    }
    static void Connect()
    {
        service = Own(Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service")));
        service.Connect();
        root = Own(service.GetFolder("\\"));
    }
    static bool AdminAction(string op)
    {
        var info =
            new ProcessStartInfo(Application.ExecutablePath, op + " " + sid + (op == "/install-system" ? " " + drives : "")) { UseShellExecute = true, Verb = "runas" };
        try
        {
            using (var p = Process.Start(info))
            {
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
            box.ClientSize = new Size(560, 490);
            box.BackColor = Color.White;
            var header = new Label {
                Text = "Для каких папок показывать размер?",
                Font = heading,
                Location = new Point(22, 16), Size = new Size(524, 36)
            };
            var intro = new Label {
                Text = "В Проводнике выберите «Вид» → «Таблица», чтобы увидеть размеры папок. Программа будет запускаться при входе в Windows.",
                Location = new Point(24, 55), Size = new Size(514, 48)
            };
            var standard = new RadioButton {
                Text = "Только доступные мне папки (рекомендуется)", Font = bold,
                Checked = true, Location = new Point(26, 108), Size = new Size(516, 26)
            };
            var one = new Label {
                Text = "Откройте «Загрузки», «Документы» или флешку, чтобы увидеть размеры папок в этом окне. Если к папке нет доступа, её размер может не появиться.",
                Location = new Point(46, 137), Size = new Size(490, 65)
            };
            var advanced = new RadioButton {
                Text = "Также показывать размер защищённых папок", Font = bold,
                Location = new Point(26, 206), Size = new Size(516, 26)
            };
            var two = new Label {
                Text = "Выберите буквы дисков для фоновой проверки с правами администратора. Выбор действует и для других носителей, которым Windows назначит эти буквы.",
                Location = new Point(46, 235), Size = new Size(490, 70)
            };
            var disks = new CheckedListBox {
                Location = new Point(46, 306), Size = new Size(490, 72), MultiColumn = true,
                ColumnWidth = 75, CheckOnClick = true
            };
            foreach (var disk in DriveInfo.GetDrives())
                if (disk.DriveType == DriveType.Fixed || disk.DriveType == DriveType.Removable)
                    disks.Items.Add(disk.Name);
            var note = new Label {
                ForeColor = Color.FromArgb(22, 69, 121), BackColor = Color.FromArgb(237, 245, 255),
                Location = new Point(24, 384), Size = new Size(512, 46),
                TextAlign = ContentAlignment.MiddleLeft, Padding = new Padding(9, 0, 9, 0)
            };
            var ok = new Button { Text = "Установить", Location = new Point(278, 441), Size = new Size(140, 36),
                                  DialogResult = DialogResult.OK };
            var cancel = new Button { Text = "Отмена", Location = new Point(426, 441), Size = new Size(110, 36),
                                      DialogResult = DialogResult.Cancel };
            Action refresh = delegate
            {
                disks.Enabled = advanced.Checked;
                note.Text =
                    advanced.Checked ? "Windows попросит разрешение. При каждом входе фоновая проверка будет работать с правами администратора."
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
                drives = new string(disks.CheckedItems.Cast<string>().Select(d => d[0]).ToArray());
                if (ValidDrives(drives)) return;
                box.DialogResult = DialogResult.None;
                MessageBox.Show(box, "Отметьте хотя бы один диск.", title);
            };
            refresh();
            box.Controls.AddRange(new Control[] { header, intro, standard, one, advanced, two, disks, note, ok, cancel });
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
            bool registered = key.GetValue(ValueName) != null;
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
                    StopLocal();
                    stopped = true;
                    RetryFile(() => File.Move(localExe, backup));
                    moved = true;
                }
                if (standard)
                {
                    File.Move(staged, localExe);
                    placed = true;
                    key.SetValue(ValueName, command);
                    StartLocal();
                }
                else if (registered) key.DeleteValue(ValueName);
                if (systemAction != null && !AdminAction(systemAction)) return false;
                if (moved && systemAction == null) RetryFile(() => File.Delete(backup));
                committed = true;
                if (moved && systemAction != null)
                {
                    try { RetryFile(() => File.Delete(backup)); }
                    catch (Exception e) when (e is IOException || e is UnauthorizedAccessException)
                    {
                        MessageBox.Show("Режим изменён. Не удалось удалить резервную копию " + backup, title);
                    }
                }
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
                        recovery.Try("Остановка клиента", StopLocal);
                        recovery.Try("Удаление " + localExe, () => RetryFile(() => File.Delete(localExe)));
                    }
                    bool restored = !moved || recovery.Try("Возврат " + backup + " в " + localExe,
                        () => RetryFile(() => File.Move(backup, localExe)));
                    if (registered) recovery.Try("Возврат автозапуска", () => key.SetValue(ValueName, command));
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
        bool first;
        using (var operation = new Mutex(false, @"Local\ExplorerFolderBytes.Setup." +
                                          (argv.Length == 0 ? "UI" : "Admin"), out first))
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
                if (argv.Length < 2 || !elevated || argv[1] != sid)
                    throw new Exception("Подтвердите запрос под той же учётной записью администратора.");
                Connect();
                if (argv.Length == 2 && argv[0] == "/remove-system")
                {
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
            Payload();
            if (mode == DialogResult.Yes)
            {
                if (!ChangeLocal(false, "/install-system")) return 2;
                message = "Подсчёт защищённых папок включён.";
            }
            else
            {
                if (!ChangeLocal(true, system ? "/remove-system" : null))
                    return 2;
                message = "Размеры доступных папок появятся в Проводнике. Выберите «Вид» → «Таблица».";
            }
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
