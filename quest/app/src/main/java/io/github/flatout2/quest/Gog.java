package io.github.flatout2.quest;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;

import static io.github.flatout2.quest.GameImport.*;

/** Offline FlatOut 2 1.0 (26697) only. The BIN contains independent zlib streams.
 * Use the known ranges, never scan for magic inside compressed bytes. All output
 * must also match the unpacked game's digests before it can be installed. */
final class Gog {
    private static final long BIN_SIZE = 2921417183L;
    private static final int CAB_SIZE = 1115221;
    private static final String CAB_HASH = "4b5da79e14ef58f2608fc5ccedfc7c6c6f782291aa5573f36af76f2903173db5";
    private final byte[] compressed = new byte[256 * 1024], plain = new byte[256 * 1024];
    private final PushbackInputStream bin;
    private long position;

    private Gog(InputStream input) {
        bin = new PushbackInputStream(input, compressed.length);
    }

    static void extract(InputStream input, GameImport job) throws IOException {
        Gog gog = new Gog(input);
        DataInputStream header = new DataInputStream(gog.bin);
        if (header.readLong() != 0x6964736b6133321aL ||
                (Integer.reverseBytes(header.readInt()) & 0xffffffffL) != BIN_SIZE)
            throw new Failure(Problem.GOG, "");
        gog.position = 12;
        job.stage(Part.DLL, out -> {
            ByteArrayOutputStream cab = new ByteArrayOutputStream(CAB_SIZE);
            gog.blocks(9943399, 11054259, cab, CAB_SIZE);
            extractDll(cab.toByteArray(), out);
        });
        gog.file(job, Part.LIST, 101810048, 101810078);
        gog.file(job, Part.EXE, 103172497, 104654884);
        gog.file(job, Part.A, 104657291, 1727365512);
        gog.file(job, Part.B, 1727365512, 2896872541L);
        gog.file(job, Part.C, 2896872541L, 2898086165L);
        gog.file(job, Part.PATCH, 2898199439L, 2898199461L);
        gog.file(job, Part.PATCH_DATA, 2898199461L, 2899221981L);
    }

    private void file(GameImport job, Part part, long from, long to) throws IOException {
        job.stage(part, out -> blocks(from, to, out, part.size));
    }

    private void blocks(long from, long to, OutputStream out, long expected) throws IOException {
        while (position < from) {
            long skipped = bin.skip(from - position);
            if (skipped == 0) {
                if (bin.read() == -1) throw new EOFException();
                skipped = 1;
            }
            position += skipped;
        }
        Inflater inflater = new Inflater();
        try {
            while (position < to) {
                if (new DataInputStream(bin).readInt() != 0x7a6c621a) throw new Failure(Problem.GOG, "");
                position += 4;
                inflater.reset();
                int n = 0;
                while (!inflater.finished()) {
                    if (inflater.needsInput()) {
                        n = bin.read(compressed, 0, (int)Math.min(to - position, compressed.length));
                        if (n <= 0) throw new EOFException();
                        position += n;
                        inflater.setInput(compressed, 0, n);
                    }
                    int count = inflater.inflate(plain);
                    if ((expected -= count) < 0 || inflater.needsDictionary()) throw new Failure(Problem.GOG, "");
                    out.write(plain, 0, count);
                }
                // The next independent GOG block can begin in the same buffer.
                int left = inflater.getRemaining();
                if (left > 0) bin.unread(compressed, n - left, left);
                position -= left;
            }
            if (expected != 0) throw new Failure(Problem.GOG, "");
        } catch (DataFormatException e) {
            throw new Failure(Problem.GOG, "");
        } finally { inflater.end(); }
    }

    static byte[] readCab(InputStream stream) throws IOException {
        byte[] cab = new byte[CAB_SIZE];
        new DataInputStream(stream).readFully(cab);
        if (stream.read() != -1) throw new Failure(Problem.INVALID, CAB);
        return cab;
    }

    // This exact Microsoft CAB has one MSZIP folder. Each 32 KiB block uses
    // the previous output as its dictionary. The catalogue precedes the DLL.
    static void extractDll(byte[] cab, OutputStream out) throws IOException {
        if (!CAB_HASH.equals(hex(sha256().digest(cab)))) throw new Failure(Problem.INVALID, CAB);
        ByteBuffer index = ByteBuffer.wrap(cab).order(ByteOrder.LITTLE_ENDIAN);
        int pos = index.getInt(60), blocks = index.getShort(64);
        int start = index.getInt(105), end = start + Math.toIntExact(Part.DLL.size);
        byte[] page = new byte[32768];
        Inflater inflater = new Inflater(true);
        try {
            int written = 0;
            for (int i = 0; i < blocks; i++) {
                int packed = index.getShort(pos + 4) & 0xffff;
                int size = index.getShort(pos + 6) & 0xffff;
                inflater.reset();
                if (i > 0) inflater.setDictionary(page);
                inflater.setInput(cab, pos + 10, packed - 2); // CFDATA header + 'CK'
                if (inflater.inflate(page) != size) throw new Failure(Problem.INVALID, CAB);
                int lo = Math.max(start - written, 0), hi = Math.min(end - written, size);
                if (lo < hi) out.write(page, lo, hi - lo);
                written += size;
                pos += 8 + packed;
            }
        } catch (DataFormatException e) {
            throw new Failure(Problem.INVALID, CAB);
        } finally { inflater.end(); }
    }
}
