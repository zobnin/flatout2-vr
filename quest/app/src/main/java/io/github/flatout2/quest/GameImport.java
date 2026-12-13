package io.github.flatout2.quest;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Only these names can be published. User profiles and VR settings never enter staging. */
final class GameImport {
    enum Part {
        EXE("FlatOut2.exe", 2990080, "612c6c45d6e675b11751fedb3a11d7674fa381cda1921ec852073464c3d5ba20",
                3004832, "b7f691d098a167ad0c6c6ff4604de6f653efdcf93b6acbdd03960973a122641f"),
        DLL("d3dx9_30.dll", 2388176, "5edeed79f2359527a55b8189cfa8b9b121cd608d44eead905a0f3436938ad532"),
        LIST("filesystem", 28, "8ad6467aa3afa1784df51072930989d392723e28bf14c6c83e9687788a868e2b",
                27, "df6f71e39cebb9faa487497c5cbc0c83faac0b233eee12ba43a0b41b9404533c"),
        A("fo2a.bfs", 1858625498, "3a3273eec60d5bd1276ddd56b75a7a2afbcbc3296f598efa0da6e0452379aa92"),
        B("fo2b.bfs", 1206130296, "ef26e72e7a3545b51f7ab617ff85595101bf50b9a1dd66523df9a031fe87c9d8"),
        C("fo2c.bfs", 1223190, "d09eda8263d0f0d9e2fb5e19060701ea923b1ce2a2870f878de4e33a549ed390"),
        PATCH("patch", 10, "2a7d37c9f2ca669a8ca046ea4a04e9cc732c42005a2c5156a3f71a8284fc8125"),
        PATCH_DATA("patch1.bfs", 1041889, "44161384b346e4ee3a0fc78062a60b82b50b0b67e0778b5e01b3fb24dadc7fd0"),
        DATA("data.bfs", 2473174138L, "ecef95a985c83813a5c57b81a6346663977269eeed1b7b35f7887d824f30c204"),
        ZOOM("zoom_platform.bfs", 1081631850, "c8f67507e11ee138af88c4065b04eb30b97fd9caa48e225184a12f7606177acb");

        private static final Part[] ALL = values();
        private static final Set<Part> BOOT_FILES = EnumSet.of(EXE, DLL, LIST);
        final String name, sha256, steamHash;
        final long size, steamSize;
        Part(String name, long size, String sha256) {
            this(name, size, sha256, size, sha256);
        }
        Part(String name, long size, String sha256, long steamSize, String steamHash) {
            this.name = name;
            this.size = size;
            this.sha256 = sha256;
            this.steamSize = steamSize;
            this.steamHash = steamHash;
        }

        boolean accepts(long length) { return length == size || length == steamSize; }

        boolean matches(long length, byte[] digest) {
            return accepts(length) && (length == size ? sha256 : steamHash).equals(hex(digest));
        }

        static Part find(String name) {
            for (Part part : ALL) if (part.name.equalsIgnoreCase(name)) return part;
            return null;
        }
    }

    enum Edition {
        GOG(EnumSet.range(Part.EXE, Part.C)),
        PATCHED(EnumSet.range(Part.EXE, Part.PATCH_DATA)),
        STEAM(EnumSet.of(Part.EXE, Part.DLL, Part.LIST, Part.DATA, Part.ZOOM));

        final Set<Part> parts;
        final long bytes;
        Edition(EnumSet<Part> parts) {
            this.parts = Collections.unmodifiableSet(parts);
            bytes = parts.stream().mapToLong(p -> parts.contains(Part.DATA) ? p.steamSize : p.size).sum();
        }

        boolean accepts(Part p, long length) {
            // The original CD archives can also be used with the Zoom executable.
            if (p == Part.EXE && this != STEAM) return p.accepts(length);
            return length == (this == STEAM ? p.steamSize : p.size);
        }
    }

    static final long RESERVE = 32L << 20;
    static final String CAB = "Apr2006_d3dx9_30_x86.cab";

    interface Progress {
        void update(String name, long done, long total) throws IOException;
        default void beginCommit() throws IOException {}
    }
    interface Source { InputStream open() throws IOException; }
    interface Writer { void write(OutputStream output) throws IOException; }
    interface Input { void extract(GameImport job) throws IOException; }

    enum Problem { MISSING, INVALID, AMBIGUOUS, SPACE, GOG, ZIP }
    static final class Failure extends IOException {
        final Problem reason;
        Failure(Problem reason, String detail) { super(detail); this.reason = reason; }
    }

    private final File live, stage, ready;
    private final Progress progress;
    private final byte[] buffer = new byte[256 * 1024];
    private final EnumSet<Part> imported = EnumSet.noneOf(Part.class);
    private long written, total;

    GameImport(File base, Progress progress) {
        live = new File(base, "gamedata");
        stage = new File(base, ".fo2-import");
        ready = new File(stage, "verified");
        this.progress = progress;
    }

    boolean installed() { return installedEdition() != null; }

    // This is only a routing hint. GameActivity always checks the binary
    // hashes under the game lock, including on direct VR launches.
    static boolean canAutoLaunch(File base) {
        return !new File(base, ".fo2-import").exists() && detectEdition(new File(base, "gamedata")) != null;
    }

    private static Edition detectEdition(File live) {
        Edition edition = new File(live, Part.LIST.name).length() == Part.LIST.steamSize ? Edition.STEAM :
                new File(live, Part.PATCH.name).exists() || new File(live, Part.PATCH_DATA.name).exists()
                        ? Edition.PATCHED : Edition.GOG;
        for (Part part : edition.parts) {
            File file = new File(live, part.name);
            if (!file.isFile() || !edition.accepts(part, file.length())) return null;
        }
        return edition;
    }

    private boolean validHash(Part part, File file) throws IOException {
        MessageDigest hash = sha256();
        try (InputStream in = new FileInputStream(file)) {
            for (int n; (n = in.read(buffer)) != -1;) hash.update(buffer, 0, n);
        }
        return part.matches(file.length(), hash.digest());
    }

    Edition installedEdition() {
        if (ready.exists()) return null;
        Edition edition = detectEdition(live);
        if (edition == null) return null;
        // Legacy adb installs have no receipt. Recheck the small binary
        // inputs at launch without hashing gigabytes of BFS every time.
        try {
            for (Part part : Part.BOOT_FILES)
                if (!validHash(part, new File(live, part.name))) return null;
        } catch (IOException e) { return null; }
        return edition;
    }

    // A killed process can leave either unverified scratch data, or a completed
    // transaction with some atomic moves still pending. Both cases are restartable.
    void recover() throws IOException {
        Files.createDirectories(new File(live, "Savegame").toPath());
        if (!stage.exists()) return;
        if (!ready.exists()) {
            discardStage();
            return;
        }
        checkDestinations();
        Edition edition;
        try {
            edition = readMarker();
            // Verify the entire remaining transaction before touching live data.
            // Staged files may have changed while the process was dead.
            for (Part part : edition.parts) {
                File src = new File(stage, part.name);
                boolean staged = src.exists();
                File file = staged ? src : new File(live, part.name);
                if (!file.isFile() || !edition.accepts(part, file.length())
                        || ((staged || Part.BOOT_FILES.contains(part)) && !validHash(part, file)))
                    throw new Failure(Problem.INVALID, part.name);
            }
        } catch (Failure invalid) {
            // A malformed marker must not permanently block a fresh import.
            discardStage();
            throw invalid;
        }
        publish(edition, true);
    }

    private Edition readMarker() throws IOException {
        if (ready.isFile() && ready.length() <= 16) {
            String name = new String(Files.readAllBytes(ready.toPath()), StandardCharsets.US_ASCII);
            for (Edition edition : Edition.values()) if (edition.name().equals(name)) return edition;
        }
        throw new Failure(Problem.INVALID, ready.getName());
    }

    private void checkDestinations() throws Failure {
        for (Part part : Part.ALL) {
            File dst = new File(live, part.name);
            if (dst.exists() && !dst.isFile()) throw new Failure(Problem.INVALID, part.name);
        }
    }

    private void publish(Edition edition, boolean recovering) throws IOException {
        for (Part part : edition.parts) {
            File src = new File(stage, part.name);
            if (recovering && !src.exists()) continue; // Already moved and checked by recover().
            Files.move(src.toPath(), new File(live, part.name).toPath(), StandardCopyOption.ATOMIC_MOVE,
                    StandardCopyOption.REPLACE_EXISTING);
        }
        // Remove obsolete archives only after all replacement moves succeeded.
        for (Part part : Part.ALL)
            if (!edition.parts.contains(part)) Files.deleteIfExists(new File(live, part.name).toPath());
        discardStage();
    }

    private void discardStage() throws IOException {
        Files.deleteIfExists(ready.toPath());
        for (Part part : Part.ALL) Files.deleteIfExists(new File(stage, part.name).toPath());
        Files.deleteIfExists(new File(stage, "pending").toPath());
        Files.delete(stage.toPath());
    }

    Edition install(Input input) throws IOException {
        imported.clear();
        written = 0;
        recover();
        checkDestinations();
        checkSpace(Edition.GOG);
        Files.createDirectory(stage.toPath());
        Edition edition;
        try {
            input.extract(this);
            edition = requireComplete(imported, new File(stage, Part.LIST.name).length() == Part.LIST.steamSize);
            for (Part part : imported)
                if (!edition.accepts(part, new File(stage, part.name).length()))
                    throw new Failure(Problem.INVALID, part.name);
            progress.beginCommit();
            File pending = new File(stage, "pending");
            try (FileOutputStream marker = new FileOutputStream(pending)) {
                marker.write(edition.name().getBytes(StandardCharsets.US_ASCII));
                marker.getFD().sync();
            }
            Files.move(pending.toPath(), ready.toPath(), StandardCopyOption.ATOMIC_MOVE);
        } finally {
            if (!ready.exists()) discardStage();
        }
        publish(edition, false);
        return edition;
    }

    private void checkSpace(Edition edition) throws IOException {
        total = edition.bytes;
        if (live.getUsableSpace() < total - written + RESERVE) throw new Failure(Problem.SPACE, "");
    }

    private static Edition editionFor(Set<Part> found, boolean steamList) throws Failure {
        Edition edition = steamList || found.contains(Part.DATA) || found.contains(Part.ZOOM) ? Edition.STEAM :
                found.contains(Part.PATCH) || found.contains(Part.PATCH_DATA) ? Edition.PATCHED : Edition.GOG;
        if (!edition.parts.containsAll(found)) throw new Failure(Problem.AMBIGUOUS, "");
        return edition;
    }

    private static Edition requireComplete(Set<Part> found, boolean steamList) throws Failure {
        Edition edition = editionFor(found, steamList);
        EnumSet<Part> needed = EnumSet.copyOf(edition.parts);
        needed.removeAll(found);
        if (!needed.isEmpty()) {
            StringJoiner names = new StringJoiner(", ");
            for (Part p : needed) names.add(p.name);
            throw new Failure(Problem.MISSING, names.toString());
        }
        return edition;
    }

    static MessageDigest sha256() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) { throw new AssertionError(e); }
    }

    static String hex(byte[] hash) {
        StringBuilder result = new StringBuilder(hash.length * 2);
        for (byte b : hash) result.append(Character.forDigit((b & 255) >>> 4, 16))
                .append(Character.forDigit(b & 15, 16));
        return result.toString();
    }

    void stage(Part part, Writer writer) throws IOException {
        if (!imported.add(part)) throw new Failure(Problem.AMBIGUOUS, part.name);
        // Reject mixed ZIPs as soon as a conflicting archive name appears.
        Edition estimate = editionFor(imported, false);
        if (estimate.bytes > total) checkSpace(estimate);
        progress.update(part.name, written, total);
        long start = written;
        MessageDigest hash = sha256();
        try (FileOutputStream file = new FileOutputStream(new File(stage, part.name))) {
            writer.write(new OutputStream() {
                @Override public void write(int b) throws IOException { write(new byte[]{(byte)b}, 0, 1); }
                @Override public void write(byte[] data, int offset, int count) throws IOException {
                    if (written - start + count > Math.max(part.size, part.steamSize))
                        throw new Failure(Problem.INVALID, part.name);
                    hash.update(data, offset, count);
                    file.write(data, offset, count);
                    written += count;
                    progress.update(part.name, written, total);
                }
            });
            file.getFD().sync();
        }
        long length = written - start;
        if (!part.matches(length, hash.digest()))
            throw new Failure(Problem.INVALID, part.name);
    }

    // Inflater streams can return only a few hundred bytes per read. Batch
    // hashing, storage writes and progress updates using the same buffer.
    private int readBlock(InputStream in) throws IOException {
        int used = 0;
        while (used < buffer.length) {
            int n = in.read(buffer, used, buffer.length - used);
            if (n < 0) break;
            if (n == 0) throw new IOException("Empty read");
            used += n;
        }
        return used;
    }

    private void copy(InputStream in, OutputStream out) throws IOException {
        for (int n; (n = readBlock(in)) > 0;) out.write(buffer, 0, n);
    }

    void folder(Map<Part, Source> files, Source cab) throws IOException {
        Set<Part> available = EnumSet.noneOf(Part.class);
        available.addAll(files.keySet());
        if (cab != null) available.add(Part.DLL);
        boolean steamList = false;
        if (available.contains(Part.LIST) && !available.contains(Part.DATA) && !available.contains(Part.A)) {
            // Report the right missing archive names even if only the index was copied.
            try (InputStream in = files.get(Part.LIST).open()) {
                int length = 0;
                while (length <= Part.LIST.size && in.read() != -1) length++;
                steamList = length == Part.LIST.steamSize;
            }
        }
        Edition edition = requireComplete(available, steamList);
        checkSpace(edition);
        for (Part p : available) {
            boolean useCab = p == Part.DLL && !files.containsKey(p);
            long start = written;
            try (InputStream in = (useCab ? cab : files.get(p)).open()) {
                stage(p, out -> {
                    if (useCab) Gog.extractDll(Gog.readCab(in), out);
                    else copy(in, out);
                });
            }
            // EXE and filesystem precede the large archives in the enum.
            if (!edition.accepts(p, written - start)) throw new Failure(Problem.INVALID, p.name);
        }
    }

    void archive(InputStream stream) throws IOException {
        String root = null;
        byte[] cab = null;
        // Bound work on unrelated entries too. Never use an archive path for output.
        long ignored = 0;
        int entries = 0;
        try (ZipInputStream zip = new ZipInputStream(stream instanceof BufferedInputStream
                ? stream : new BufferedInputStream(stream, buffer.length))) {
            for (ZipEntry entry; (entry = zip.getNextEntry()) != null;) {
                if (++entries > 100000) throw new Failure(Problem.ZIP, "");
                String path = entry.getName().replace('\\', '/');
                int slash = path.lastIndexOf('/') + 1;
                String name = path.substring(slash);
                String dir = path.substring(0, slash);
                Part part = Part.find(name);
                boolean isCab = CAB.equalsIgnoreCase(name);
                if (part == null && !isCab) {
                    for (int n; (n = readBlock(zip)) > 0;) {
                        progress.update("", written, total);
                        if ((ignored += n) > (4L << 30)) throw new Failure(Problem.ZIP, "");
                    }
                    continue;
                }
                if (dir.startsWith("/") || ("/" + dir).contains("/../")) throw new Failure(Problem.ZIP, "");
                String redist = "__redist/directx/";
                if (isCab && dir.toLowerCase(Locale.ROOT).endsWith(redist))
                    dir = dir.substring(0, dir.length() - redist.length());
                if (root != null && !root.equals(dir)) throw new Failure(Problem.AMBIGUOUS, name);
                root = dir;
                if (isCab) {
                    if (cab != null) throw new Failure(Problem.AMBIGUOUS, name);
                    cab = Gog.readCab(zip);
                } else {
                    if (entry.getSize() >= 0 && !part.accepts(entry.getSize())) throw new Failure(Problem.INVALID, name);
                    stage(part, out -> copy(zip, out));
                }
            }
        }
        if (root == null) throw new Failure(Problem.ZIP, "");
        if (cab != null && !imported.contains(Part.DLL)) {
            byte[] data = cab;
            stage(Part.DLL, out -> Gog.extractDll(data, out));
        }
    }
}
