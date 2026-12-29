// Combined setup for both games, built by tools/build_installer.py with the .NET
// Framework csc that every Windows 10/11 already has. Game detection comes from
// MWR-VR's installer; the overview, update, uninstall and shortcut features follow
// OptiLord's.
//
// Ownership rule: setup removes only files named in its own manifest. h2-mod,
// overlord-mwr and mods also hold base data, profiles and other mods, so no folder
// is ever deleted unless it is empty.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows.Forms;
using Microsoft.Win32;

sealed class Game
{
	public string Id, Name, Folder, Display, Shortcut;
	public string[] Exes, Processes;

	public static readonly Game[] All =
	{
		new Game
		{
			Id = "mw2", Name = "Modern Warfare 2 Campaign Remastered", Shortcut = "Overlord MW2 VR",
			Folder = "Call of Duty Modern Warfare 2 Campaign Remastered", Display = "Modern Warfare 2 Campaign Remastered",
			Exes = new[] { "MW2CR.exe", "h2_sp64_bnet_ship.exe" }, Processes = new[] { "MW2CR", "h2_sp64_bnet_ship" },
		},
		new Game
		{
			Id = "mw1", Name = "Modern Warfare Remastered", Shortcut = "MWR VR",
			Folder = "Call of Duty Modern Warfare Remastered", Display = "Modern Warfare Remastered",
			Exes = new[] { "h1_sp64_ship.exe" }, Processes = new[] { "h1_sp64_ship" },
		},
	};

	public static Game Find(string id)
	{
		foreach (var game in All) if (string.Equals(game.Id, id, StringComparison.OrdinalIgnoreCase)) return game;
		return null;
	}

	public bool IsIn(string folder)
	{
		try
		{
			if (string.IsNullOrEmpty(folder)) return false;
			foreach (var exe in Exes) if (File.Exists(Path.Combine(folder, exe))) return true;
		}
		catch (ArgumentException) { } // Paths scraped from product.db may be malformed.
		catch (NotSupportedException) { }
		return false;
	}
}

static class Payload
{
	public static Stream Open(string name) { return Assembly.GetExecutingAssembly().GetManifestResourceStream(name); }
	public static bool Has(Game game) { using (var stream = Open(game.Id + ".zip")) return stream != null; }
	public static string Version(Game game)
	{
		using (var stream = Open(game.Id + ".version"))
			return stream == null ? "" : new StreamReader(stream, Encoding.UTF8).ReadToEnd().Trim();
	}
}

// overlord-setup-manifest.txt: "key: value" lines, an empty line, then one installed
// path per line, relative to the game folder with forward slashes.
sealed class Manifest
{
	public const string FileName = "overlord-setup-manifest.txt";
	public string Version = "";
	public readonly List<string> Files = new List<string>();

	public static Manifest Load(string folder)
	{
		var path = Path.Combine(folder, FileName);
		if (!File.Exists(path)) return null;
		var result = new Manifest();
		var header = true;
		foreach (var line in File.ReadAllLines(path, Encoding.UTF8))
		{
			if (header && line.Length == 0) header = false;
			else if (header) { if (line.StartsWith("version: ")) result.Version = line.Substring(9); }
			else if (line.Length != 0) result.Files.Add(line);
		}
		return result;
	}

	public void Save(string folder, Game game)
	{
		var text = new StringBuilder();
		text.Append("game: ").Append(game.Id).Append('\n').Append("version: ").Append(Version).Append("\n\n");
		foreach (var file in Files) text.Append(file).Append('\n');
		File.WriteAllText(Path.Combine(folder, FileName), text.ToString(), new UTF8Encoding(false));
	}
}

static class Engine
{
	public const string UninstallerName = "Overlord-Uninstall.exe";
	const string StagingName = "overlord-setup-staging";
	// Game data, saves and other mods. No payload path may start here.
	static readonly string[] Foreign = { "data", "main", "players2", "mods", ".battle.net", "zone" };

	// Absolute target of a relative payload or manifest path; throws for anything
	// that leaves the game folder, names game data, or passes through a link.
	public static string Resolve(string folder, string relative, Game game)
	{
		var bad = new IOException("Unsafe path in setup data: " + relative);
		if (string.IsNullOrEmpty(relative) || relative.IndexOfAny(new[] { '\\', ':', '*', '?', '"', '<', '>', '|' }) >= 0) throw bad;
		var parts = relative.Split('/');
		foreach (var part in parts)
			if (part.Length == 0 || part == "." || part == ".." || part.EndsWith(".") || part.EndsWith(" ")) throw bad;
		foreach (var name in Foreign) if (string.Equals(parts[0], name, StringComparison.OrdinalIgnoreCase)) throw bad;
		if (parts.Length == 1)
			foreach (var exe in game.Exes) if (string.Equals(parts[0], exe, StringComparison.OrdinalIgnoreCase)) throw bad;
		var target = Path.GetFullPath(folder);
		foreach (var part in parts)
		{
			target = Path.Combine(target, part);
			if ((File.Exists(target) || Directory.Exists(target)) && (File.GetAttributes(target) & FileAttributes.ReparsePoint) != 0)
				throw new IOException("Setup does not write through links: " + target);
		}
		return target;
	}

	public static string RunningProcess(Game game)
	{
		foreach (var name in new List<string>(game.Processes) { "overlord", "overlord-debug" })
			if (Process.GetProcessesByName(name).Length > 0) return name + ".exe";
		return null;
	}

	static void RemoveFile(string path)
	{
		if (!File.Exists(path)) return;
		File.SetAttributes(path, FileAttributes.Normal);
		File.Delete(path);
	}

	// Deletes the parent folders of a removed file while they are empty.
	static void Prune(string folder, string path)
	{
		var root = Path.GetFullPath(folder).TrimEnd('\\', '/');
		for (var parent = Path.GetDirectoryName(path);
			parent != null && parent.Length > root.Length && Directory.Exists(parent); parent = Path.GetDirectoryName(parent))
		{
			if (Directory.GetFileSystemEntries(parent).Length != 0) return;
			Directory.Delete(parent);
		}
	}

	public static void Install(Game game, string folder, Action<int> progress)
	{
		if (!game.IsIn(folder)) throw new IOException("This folder does not contain " + game.Name + ":\n" + folder);
		var previous = Manifest.Load(folder);
		var next = new Manifest { Version = Payload.Version(game) };
		var staging = Path.Combine(folder, StagingName);
		if (Directory.Exists(staging)) Directory.Delete(staging, true);
		Directory.CreateDirectory(staging);
		try
		{
			// Extract everything first: a damaged download or a full disk leaves the
			// installed version as it was.
			using (var stream = Payload.Open(game.Id + ".zip"))
			using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
			{
				var done = 0;
				foreach (var entry in zip.Entries)
				{
					progress(90 * done++ / Math.Max(1, zip.Entries.Count));
					if (entry.FullName.EndsWith("/")) continue;
					Resolve(folder, entry.FullName, game);
					var target = Path.Combine(staging, entry.FullName.Replace('/', Path.DirectorySeparatorChar));
					Directory.CreateDirectory(Path.GetDirectoryName(target));
					entry.ExtractToFile(target, true);
					if (new FileInfo(target).Length != entry.Length) throw new IOException("Damaged setup data: " + entry.FullName);
					next.Files.Add(entry.FullName);
				}
			}
			if (!next.Files.Contains("overlord.exe")) throw new IOException("This setup contains no overlord.exe.");
			var ours = new HashSet<string>(next.Files, StringComparer.OrdinalIgnoreCase);
			// Until the new manifest is written, own both versions: an interrupted
			// update can then still be repaired or uninstalled.
			var both = new Manifest { Version = next.Version + " (incomplete)" };
			both.Files.AddRange(next.Files);
			if (previous != null) foreach (var file in previous.Files) if (!ours.Contains(file)) both.Files.Add(file);
			both.Save(folder, game);
			foreach (var file in next.Files)
			{
				var target = Resolve(folder, file, game);
				Directory.CreateDirectory(Path.GetDirectoryName(target));
				RemoveFile(target);
				File.Move(Path.Combine(staging, file.Replace('/', Path.DirectorySeparatorChar)), target);
			}
			if (previous != null)
				foreach (var file in previous.Files)
				{
					if (ours.Contains(file)) continue;
					var target = Resolve(folder, file, game);
					RemoveFile(target);
					Prune(folder, target);
				}
			using (var stream = Payload.Open("uninstall.exe"))
				if (stream != null)
					using (var output = File.Create(Path.Combine(folder, UninstallerName))) stream.CopyTo(output);
			next.Save(folder, game);
			progress(100);
		}
		finally { if (Directory.Exists(staging)) Directory.Delete(staging, true); }
	}

	public static void Uninstall(Game game, string folder)
	{
		var manifest = Manifest.Load(folder);
		if (manifest == null) throw new IOException("This setup has not installed anything in:\n" + folder);
		var targets = new List<string>();
		foreach (var file in manifest.Files) targets.Add(Resolve(folder, file, game));
		foreach (var target in targets) { RemoveFile(target); Prune(folder, target); }
		RemoveFile(Path.Combine(folder, Manifest.FileName));
		var uninstaller = Path.Combine(folder, UninstallerName);
		if (!string.Equals(Path.GetFullPath(uninstaller), Path.GetFullPath(Assembly.GetExecutingAssembly().Location), StringComparison.OrdinalIgnoreCase))
			RemoveFile(uninstaller);
		else // A running program cannot delete itself.
			Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "cmd.exe"),
				"/d /c ping 127.0.0.1 -n 3 >nul & del /f /q \"" + uninstaller + "\"")
				{ CreateNoWindow = true, UseShellExecute = false, WorkingDirectory = Environment.SystemDirectory });
	}

	// MW2's base H2-Mod fastfiles come with Overlord's own release, not with a client build.
	public static bool MissingBaseData(Game game, string folder)
	{
		if (game.Id != "mw2") return false;
		var root = Path.Combine(folder, "h2-mod");
		return !Directory.Exists(root) || Directory.GetFiles(root, "h2_mod_common.ff", SearchOption.AllDirectories).Length == 0;
	}
}

static class Detect
{
	public struct Install { public string Store, Folder; }

	public static List<Install> Find(Game game)
	{
		var result = new List<Install>();
		Action<string, IEnumerable<string>> add = (store, folders) =>
		{
			foreach (var folder in folders)
			{
				if (!game.IsIn(folder)) continue;
				var full = Path.GetFullPath(folder).TrimEnd('\\', '/');
				var known = false;
				foreach (var i in result) known |= string.Equals(i.Folder, full, StringComparison.OrdinalIgnoreCase);
				if (!known) result.Add(new Install { Store = store, Folder = full });
			}
		};
		add("Last used", new[] { Shell.LastFolder(game) });
		add("Steam", Steam(game));
		add("Battle.net", BattleNet(game));
		return result;
	}

	static string Value(RegistryKey hive, string key, string name)
	{
		using (var k = hive.OpenSubKey(key)) return k == null ? null : k.GetValue(name) as string;
	}

	// Every library in libraryfolders.vdf.
	static IEnumerable<string> Steam(Game game)
	{
		var roots = new List<string>();
		foreach (var root in new[] { Value(Registry.LocalMachine, @"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
			Value(Registry.LocalMachine, @"SOFTWARE\Valve\Steam", "InstallPath"), Value(Registry.CurrentUser, @"Software\Valve\Steam", "SteamPath") })
			if (root != null) roots.Add(root.Replace('/', '\\'));
		var libraries = new List<string>(roots);
		foreach (var root in roots)
			try
			{
				foreach (Match m in Regex.Matches(File.ReadAllText(Path.Combine(root, @"steamapps\libraryfolders.vdf")), "\"path\"\\s*\"([^\"]+)\""))
					libraries.Add(m.Groups[1].Value.Replace(@"\\", @"\"));
			}
			catch (IOException) { }
			catch (UnauthorizedAccessException) { }
		var folders = new List<string>();
		foreach (var library in libraries) folders.Add(Path.Combine(library, @"steamapps\common", game.Folder));
		return folders;
	}

	// The agent's product.db is a protobuf: a path may be followed by a printable tag
	// byte, so shorter spellings are offered too. IsIn() decides which is real.
	public static IEnumerable<string> PathsIn(byte[] database)
	{
		foreach (Match m in Regex.Matches(Encoding.UTF8.GetString(database), @"[A-Za-z]:[\\/][^\x00-\x1f""<>|*?:]*"))
			for (var cut = 0; cut < 3 && m.Length - cut > 3; ++cut)
				yield return m.Value.Substring(0, m.Length - cut).Replace('/', '\\');
	}

	static IEnumerable<string> BattleNet(Game game)
	{
		var folders = new List<string>();
		foreach (var hive in new[] { Registry.LocalMachine, Registry.CurrentUser })
			foreach (var key in new[] { @"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall", @"SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall" })
				using (var root = hive.OpenSubKey(key))
				{
					if (root == null) continue;
					foreach (var name in root.GetSubKeyNames())
					{
						var display = Value(root, name, "DisplayName");
						var location = Value(root, name, "InstallLocation");
						if (display != null && location != null && display.IndexOf(game.Display, StringComparison.OrdinalIgnoreCase) >= 0)
							folders.Add(location.Trim('"'));
					}
				}
		try
		{
			folders.AddRange(PathsIn(File.ReadAllBytes(Path.Combine(
				Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), @"Battle.net\Agent\product.db"))));
		}
		catch (IOException) { } // An unreadable agent database only skips this source.
		catch (UnauthorizedAccessException) { }
		foreach (var drive in DriveInfo.GetDrives())
		{
			if (drive.DriveType != DriveType.Fixed) continue;
			foreach (var parent in new[] { @"Program Files (x86)", @"Program Files", @"Games", @"Battle.net", @"Battle.net\Games", @"Blizzard", "" })
				folders.Add(Path.Combine(drive.RootDirectory.FullName, parent, game.Folder));
		}
		return folders;
	}
}

// Per-user Windows integration. None of it is needed to play, so failures are ignored.
static class Shell
{
	static string AppKey(Game game) { return @"Software\OverlordSetup\" + game.Id; }
	static string UninstallKey(Game game) { return @"Software\Microsoft\Windows\CurrentVersion\Uninstall\OverlordSetup-" + game.Id; }
	static string Link(Game game) { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), game.Shortcut + ".lnk"); }

	public static string LastFolder(Game game)
	{
		using (var key = Registry.CurrentUser.OpenSubKey(AppKey(game))) return key == null ? null : key.GetValue("Folder") as string;
	}

	public static void Register(Game game, string folder, bool shortcut)
	{
		try
		{
			using (var key = Registry.CurrentUser.CreateSubKey(AppKey(game))) key.SetValue("Folder", folder);
			using (var key = Registry.CurrentUser.CreateSubKey(UninstallKey(game)))
			{
				key.SetValue("DisplayName", "Overlord VR for " + game.Name);
				key.SetValue("DisplayVersion", Payload.Version(game));
				key.SetValue("DisplayIcon", Path.Combine(folder, "overlord.exe"));
				key.SetValue("InstallLocation", folder);
				key.SetValue("UninstallString", "\"" + Path.Combine(folder, Engine.UninstallerName) + "\" /uninstall " + game.Id);
				key.SetValue("NoModify", 1);
				key.SetValue("NoRepair", 1);
			}
		}
		catch (Exception) { }
		if (!shortcut) return;
		try
		{
			var shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
			var link = shell.GetType().InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { Link(game) });
			Action<string, object> set = (name, value) => link.GetType().InvokeMember(name, BindingFlags.SetProperty, null, link, new[] { value });
			set("TargetPath", Path.Combine(folder, "overlord.exe"));
			set("WorkingDirectory", folder);
			set("IconLocation", Path.Combine(folder, "overlord.exe") + ",0");
			link.GetType().InvokeMember("Save", BindingFlags.InvokeMethod, null, link, null);
		}
		catch (Exception) { }
	}

	public static void Unregister(Game game)
	{
		try
		{
			Registry.CurrentUser.DeleteSubKeyTree(AppKey(game), false);
			Registry.CurrentUser.DeleteSubKeyTree(UninstallKey(game), false);
			File.Delete(Link(game));
		}
		catch (Exception) { }
	}
}

sealed class Row
{
	public Game Game;
	public ComboBox Folder;
	public Label State;
	public Button Install, Uninstall, Play;
	public string Path { get { return Folder.Text.Trim(); } }
}

sealed class Window : Form
{
	readonly List<Row> rows = new List<Row>();
	readonly CheckBox shortcut = new CheckBox { Text = "Create desktop shortcuts", Checked = true, Width = 640, Height = 24 };
	readonly ProgressBar progress = new ProgressBar { Width = 640, Height = 14 };

	public Window()
	{
		Text = "Overlord combined setup";
		FormBorderStyle = FormBorderStyle.FixedDialog; MaximizeBox = false;
		StartPosition = FormStartPosition.CenterScreen;
		SuspendLayout();
		// Positions below are for 96 dpi; the form scales them.
		AutoScaleDimensions = new SizeF(96, 96);
		AutoScaleMode = AutoScaleMode.Dpi;
		Font = SystemFonts.MessageBoxFont;
		var y = 14;
		Place(this, new Label { Width = 640, Height = 56,
			Text = "Unofficial build of Overlord (Aeka0), MWR-VR (lesan0622) and OptiLord (TechnoidVR).\n" +
				"Only files this setup installed are ever removed. Saves, settings and other mods stay." }, 14, y);
		y += 64;
		foreach (var game in Game.All) { Place(this, Section(game), 14, y); y += 144; }
		Place(this, shortcut, 16, y);
		Place(this, progress, 14, y + 32);
		ClientSize = new Size(668, y + 60);
		ResumeLayout(false);
	}

	static void Place(Control parent, Control child, int x, int y)
	{
		child.Location = new Point(x, y);
		parent.Controls.Add(child);
	}

	Control Section(Game game)
	{
		var row = new Row { Game = game };
		rows.Add(row);
		var box = new GroupBox { Text = game.Name, Width = 640, Height = 134 };
		row.Folder = new ComboBox { Width = 510, DropDownStyle = ComboBoxStyle.DropDown };
		foreach (var found in Detect.Find(game)) row.Folder.Items.Add(found.Folder);
		if (row.Folder.Items.Count > 0) row.Folder.SelectedIndex = 0;
		var browse = new Button { Text = "Browse...", Width = 94, Height = 27 };
		row.State = new Label { Width = 612, Height = 34 };
		row.Install = new Button { Width = 110, Height = 28 };
		row.Play = new Button { Text = "Play", Width = 110, Height = 28 };
		row.Uninstall = new Button { Text = "Uninstall", Width = 110, Height = 28 };
		Place(box, row.Folder, 14, 25);
		Place(box, browse, 532, 24);
		Place(box, row.State, 12, 58);
		Place(box, row.Install, 14, 94);
		Place(box, row.Play, 130, 94);
		Place(box, row.Uninstall, 246, 94);

		row.Folder.TextChanged += (s, e) => Refresh(row);
		browse.Click += (s, e) =>
		{
			using (var dialog = new FolderBrowserDialog { Description = "Choose the " + game.Name + " folder (the one with " + string.Join(" or ", game.Exes) + ")." })
				if (dialog.ShowDialog(this) == DialogResult.OK) row.Folder.Text = dialog.SelectedPath;
		};
		row.Install.Click += (s, e) => Run(row, () =>
		{
			var folder = row.Path;
			Engine.Install(game, folder, value => { progress.Value = value; Application.DoEvents(); });
			Shell.Register(game, folder, shortcut.Checked);
			MessageBox.Show(this, "Installed.\n\nStart your headset's PC connection first, then overlord.exe in the game folder or the desktop shortcut." +
				(Engine.MissingBaseData(game, folder) ? "\n\nThe base H2-Mod files (h2_mod_common.ff) are not in this folder. " +
					"Install Overlord's own release once, then run this setup again." : ""), Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
		});
		row.Uninstall.Click += (s, e) => Program.ConfirmUninstall(this, game, row.Path, () => Run(row, () =>
		{
			Engine.Uninstall(game, row.Path);
			Shell.Unregister(game);
		}));
		row.Play.Click += (s, e) => Run(row, () => Process.Start(new ProcessStartInfo(Path.Combine(row.Path, "overlord.exe")) { WorkingDirectory = row.Path }));
		Refresh(row);
		return box;
	}

	void Refresh(Row row)
	{
		var valid = row.Game.IsIn(row.Path);
		Manifest manifest = null;
		if (valid) try { manifest = Manifest.Load(row.Path); } catch (IOException) { } catch (UnauthorizedAccessException) { }
		var client = valid && File.Exists(Path.Combine(row.Path, "overlord.exe"));
		var offered = Payload.Version(row.Game);
		row.State.Text = !valid ? (row.Path.Length == 0 ? "Not found. Choose the game folder." : "This folder does not contain the game.") :
			manifest != null ? "Installed: " + manifest.Version + (manifest.Version == offered ? "" : "    In this setup: " + offered) :
			client ? "A version copied in by hand is here. Installing replaces its files.    In this setup: " + offered :
			"Not installed.    In this setup: " + offered;
		row.Install.Text = manifest == null ? "Install" : manifest.Version == offered ? "Repair" : "Update";
		row.Install.Enabled = valid && Payload.Has(row.Game);
		row.Uninstall.Enabled = manifest != null;
		row.Play.Enabled = client;
	}

	void Run(Row row, Action action)
	{
		Enabled = false;
		try { if (Program.WaitForExit(this, row.Game)) action(); }
		catch (Exception e) { Program.Fail(this, e); }
		finally { Enabled = true; progress.Value = 0; Refresh(row); }
	}
}

static class Program
{
	const string Title = "Overlord combined setup";

	public static bool WaitForExit(IWin32Window owner, Game game)
	{
		string running;
		while ((running = Engine.RunningProcess(game)) != null)
			if (MessageBox.Show(owner, running + " is running. Close it, then choose Retry.", Title, MessageBoxButtons.RetryCancel, MessageBoxIcon.Warning) != DialogResult.Retry)
				return false;
		return true;
	}

	public static void Fail(IWin32Window owner, Exception e)
	{
		MessageBox.Show(owner, e.Message + (e is UnauthorizedAccessException ?
			"\n\nWindows does not let this program change the game folder. Right-click the setup and choose Run as administrator." : ""),
			Title, MessageBoxButtons.OK, MessageBoxIcon.Error);
	}

	public static void ConfirmUninstall(IWin32Window owner, Game game, string folder, Action action)
	{
		if (MessageBox.Show(owner, "Remove the VR mod from " + game.Name + "?\n\n" + folder +
			"\n\nSaves, settings, base H2-Mod files and other mods stay.", Title, MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes) action();
	}

	static string Option(string[] args, string name)
	{
		for (var i = 0; i + 1 < args.Length; ++i) if (string.Equals(args[i], name, StringComparison.OrdinalIgnoreCase)) return args[i + 1];
		return null;
	}

	static bool Flag(string[] args, string name)
	{
		foreach (var arg in args) if (string.Equals(arg, name, StringComparison.OrdinalIgnoreCase)) return true;
		return false;
	}

	// Without arguments: the window. Scripted use (no dialogs, exit code 0 on success,
	// 2 when the game is missing or running, 1 with the reason in /log otherwise):
	//   /list <file>                                   detected folders
	//   /install <mw2|mw1> [/dir <folder>] [/files-only] [/log <file>]
	//   /uninstall <mw2|mw1> /quiet [/dir <folder>] [/files-only] [/log <file>]
	// /files-only leaves the registry and desktop alone.
	[STAThread]
	static int Main(string[] args)
	{
		try
		{
			if (Option(args, "/list") != null)
			{
				var lines = new List<string>();
				foreach (var game in Game.All) foreach (var i in Detect.Find(game)) lines.Add(game.Id + "\t" + i.Store + "\t" + i.Folder);
				File.WriteAllLines(Option(args, "/list"), lines.ToArray());
				return 0;
			}
			var install = Game.Find(Option(args, "/install"));
			var uninstall = Game.Find(Option(args, "/uninstall"));
			if (install != null || (uninstall != null && Flag(args, "/quiet"))) return Quiet(args, install ?? uninstall, install != null);
			Application.EnableVisualStyles();
			if (uninstall != null) // Started from Windows' list of apps, in the game folder.
			{
				var folder = Option(args, "/dir") ?? Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
				ConfirmUninstall(null, uninstall, folder, () =>
				{
					if (!WaitForExit(null, uninstall)) return;
					Engine.Uninstall(uninstall, folder);
					Shell.Unregister(uninstall);
					MessageBox.Show("Removed.", Title, MessageBoxButtons.OK, MessageBoxIcon.Information);
				});
				return 0;
			}
			Application.Run(new Window());
			return 0;
		}
		catch (Exception e)
		{
			Fail(null, e);
			return 1;
		}
	}

	static int Quiet(string[] args, Game game, bool install)
	{
		try
		{
			var folder = Option(args, "/dir");
			if (folder == null)
			{
				var found = Detect.Find(game);
				if (found.Count == 0) return 2;
				folder = found[0].Folder;
			}
			if (Engine.RunningProcess(game) != null) return 2;
			if (install) Engine.Install(game, folder, value => { });
			else Engine.Uninstall(game, folder);
			if (!Flag(args, "/files-only")) { if (install) Shell.Register(game, folder, true); else Shell.Unregister(game); }
			return 0;
		}
		catch (Exception e)
		{
			if (Option(args, "/log") != null) File.WriteAllText(Option(args, "/log"), e.ToString());
			return 1;
		}
	}
}
