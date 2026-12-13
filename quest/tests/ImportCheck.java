package io.github.flatout2.quest;

import java.io.*;
import java.nio.file.Files;
import java.util.EnumMap;
import java.util.zip.*;

/** Arguments: scratch directory, 26697 BIN, prepared GOG folder, optional Steam ZIP or folder. */
public final class ImportCheck {
    private static void makeZip(File archive, File source, GameImport.Edition edition) throws IOException {
        try (ZipOutputStream zip = new ZipOutputStream(new BufferedOutputStream(new FileOutputStream(archive)))) {
            zip.setLevel(Deflater.NO_COMPRESSION);
            zip.putNextEntry(new ZipEntry("FlatOut/Savegame/profile"));
            zip.write(1);
            for (GameImport.Part p : edition.parts) {
                zip.putNextEntry(new ZipEntry("FlatOut/" + p.name));
                Files.copy(new File(source, p.name).toPath(), zip);
            }
        }
    }

    private static void rejectRecovery(GameImport job, File pending, String marker) throws IOException {
        Files.writeString(new File(pending, "verified").toPath(), marker);
        try {
            job.recover();
            throw new AssertionError("accepted damaged transaction: " + marker);
        } catch (GameImport.Failure expected) {
            if (expected.reason != GameImport.Problem.INVALID || pending.exists()
                    || job.installedEdition() != GameImport.Edition.PATCHED) throw expected;
        }
    }

    public static void main(String[] args) throws Exception {
        File base = Files.createTempDirectory(new File(args[0]).toPath(), "import-").toFile();
        File live = new File(base, "gamedata");
        File profile = new File(live, "Savegame/profile");
        File source = new File(args[2]);
        int[] updates = {0};
        GameImport job = new GameImport(base, (name, done, total) -> updates[0]++);
        job.recover();
        Files.write(profile.toPath(), new byte[]{42});
        try (InputStream stream = new FileInputStream(args[1])) {
            job.install(target -> Gog.extract(stream, target));
        }
        if (!job.installed()) throw new AssertionError("BIN");
        System.out.println("GOG OK " + live);
        // Simulate process loss after some verified files were already moved.
        File pending = new File(base, ".fo2-import");
        Files.createDirectory(pending.toPath());
        Files.move(new File(live, "fo2c.bfs").toPath(), new File(pending, "fo2c.bfs").toPath());
        Files.writeString(new File(pending, "verified").toPath(), "PATCHED");
        if (job.installed() || GameImport.canAutoLaunch(base)) throw new AssertionError("partial install was playable");
        job.recover();
        if (!job.installed() || !GameImport.canAutoLaunch(base)) throw new AssertionError("recovery");
        // A routing hint must never bypass the final executable hash check.
        try (RandomAccessFile exe = new RandomAccessFile(new File(live, "FlatOut2.exe"), "rw")) {
            int first = exe.read();
            exe.seek(0);
            exe.write(first ^ 1);
            if (job.installed()) throw new AssertionError("same-length corrupt EXE");
            exe.seek(0);
            exe.write(first);
        }
        Files.createDirectory(pending.toPath());
        rejectRecovery(job, pending, "PAT");
        Files.createDirectory(pending.toPath());
        Files.write(new File(pending, "FlatOut2.exe").toPath(), new byte[(int)GameImport.Part.EXE.size]);
        rejectRecovery(job, pending, "PATCHED");
        Files.createDirectory(pending.toPath());
        if (args.length > 3 && new File(args[3]).isDirectory()) {
            for (String name : new String[]{"FlatOut2.exe", "filesystem"})
                Files.copy(new File(args[3], name).toPath(), new File(pending, name).toPath());
        }
        rejectRecovery(job, pending, "STEAM");
        System.out.println("Partial, malformed, corrupt and incomplete transactions OK");
        try {
            job.install(target -> target.stage(GameImport.Part.EXE,
                    out -> out.write(new byte[(int)GameImport.Part.EXE.size])));
            throw new AssertionError("corrupt executable");
        } catch (GameImport.Failure expected) {
            if (expected.reason != GameImport.Problem.INVALID || !job.installed()) throw expected;
        }
        EnumMap<GameImport.Part,GameImport.Source> folder = new EnumMap<>(GameImport.Part.class);
        for (GameImport.Part p : GameImport.Edition.PATCHED.parts)
            folder.put(p, () -> new FileInputStream(new File(source, p.name)));
        if (args.length > 3 && new File(args[3]).isDirectory()) {
            EnumMap<GameImport.Part, GameImport.Source> mixed = new EnumMap<>(folder);
            mixed.put(GameImport.Part.LIST, () -> new FileInputStream(new File(args[3], "filesystem")));
            mixed.put(GameImport.Part.A, () -> { throw new AssertionError("read BFS after mixed index"); });
            try {
                job.install(target -> target.folder(mixed, null));
                throw new AssertionError("mixed folder");
            } catch (GameImport.Failure expected) {
                if (expected.reason != GameImport.Problem.INVALID) throw expected;
            }
        }
        GameImport interrupted = new GameImport(base, (name, done, total) -> {
            if (done > 8000000) throw new InterruptedIOException();
        });
        try {
            interrupted.install(target -> target.folder(folder, null));
            throw new AssertionError("cancel");
        } catch (InterruptedIOException expected) {}
        if (!job.installed() || new File(base, ".fo2-import").exists()) throw new AssertionError("cleanup");
        folder.remove(GameImport.Part.PATCH);
        try {
            job.install(target -> target.folder(folder, null));
            throw new AssertionError("incomplete patch");
        } catch (GameImport.Failure expected) {
            if (expected.reason != GameImport.Problem.MISSING) throw expected;
        }
        folder.remove(GameImport.Part.PATCH_DATA);
        GameImport lateCancel = new GameImport(base, new GameImport.Progress() {
            @Override public void update(String file, long done, long total) {}
            @Override public void beginCommit() throws IOException { throw new InterruptedIOException(); }
        });
        try {
            lateCancel.install(target -> target.folder(folder, null));
            throw new AssertionError("late cancellation ignored");
        } catch (InterruptedIOException expected) {
            if (pending.exists() || job.installedEdition() != GameImport.Edition.PATCHED)
                throw new AssertionError("late cancellation replaced live files");
        }
        job.install(target -> target.folder(folder, null));
        if (!job.installed() || new File(live, "patch").exists()) throw new AssertionError("folder");
        System.out.println("Early and late cancellation, missing patch and folder OK");
        File archive = new File(base, "game.zip");
        makeZip(archive, source, GameImport.Edition.PATCHED);
        updates[0] = 0;
        job.install(target -> target.archive(new FileInputStream(archive)));
        if (!job.installed() || !new File(live, "patch").isFile()
                || Files.readAllBytes(profile.toPath())[0] != 42) throw new AssertionError("ZIP / profile");
        if (updates[0] > 15000) throw new AssertionError("unbatched writes: " + updates[0]);
        System.out.println("ZIP and profile OK, progress updates: " + updates[0]);
        Files.delete(archive.toPath());
        if (args.length > 3) {
            File steam = new File(args[3]);
            if (steam.isDirectory()) makeZip(archive, steam, GameImport.Edition.STEAM);
            job.install(target -> target.archive(new FileInputStream(steam.isDirectory() ? archive : steam)));
            if (steam.isDirectory()) Files.delete(archive.toPath());
            if (job.installedEdition() != GameImport.Edition.STEAM || new File(live, "patch").exists()
                    || new File(live, "fo2a.bfs").exists() || Files.readAllBytes(profile.toPath())[0] != 42)
                throw new AssertionError("Steam upgrade");
            System.out.println("Steam ZIP and change of edition OK");
        }
        for (GameImport.Part p : job.installedEdition().parts) Files.delete(new File(live, p.name).toPath());
        Files.delete(profile.toPath());
        Files.delete(profile.getParentFile().toPath());
        Files.delete(live.toPath());
        Files.delete(base.toPath());
    }
}
