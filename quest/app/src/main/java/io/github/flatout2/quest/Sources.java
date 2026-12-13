package io.github.flatout2.quest;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.*;
import java.util.*;

import static io.github.flatout2.quest.GameImport.*;

/** A system document, a folder granted by the user, or the app's USB inbox. */
final class Sources {
    private static InputStream open(ContentResolver resolver, Uri uri) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) throw new IOException();
        InputStream stream = resolver.openInputStream(uri);
        if (stream == null) throw new FileNotFoundException();
        return stream;
    }

    private static void unpack(Source file, GameImport job) throws IOException {
        try (BufferedInputStream in = new BufferedInputStream(file.open(), 256 * 1024)) {
            in.mark(2);
            int first = in.read(), second = in.read();
            in.reset();
            if (first == 'P' && second == 'K') job.archive(in);
            else if (first == 'i' && second == 'd') Gog.extract(in, job);
            else throw new Failure(Problem.GOG, "");
        }
    }

    static Input document(ContentResolver resolver, Uri uri, boolean tree) {
        return job -> {
            if (tree) {
                Sources folder = new Sources();
                folder.list(resolver, uri, DocumentsContract.getTreeDocumentId(uri), 0);
                folder.extract(job);
            } else unpack(() -> open(resolver, uri), job);
        };
    }

    static Input local(File file) {
        return job -> {
            if (file.isDirectory()) {
                Sources folder = new Sources();
                folder.list(file, 0);
                folder.extract(job);
            } else unpack(() -> new FileInputStream(file), job);
        };
    }

    static List<File> inbox(File dir) {
        List<File> result = new ArrayList<>();
        File[] children = dir == null ? null : dir.listFiles();
        if (children == null) return result;
        boolean loose = false;
        for (File child : children) {
            String name = child.getName().toLowerCase(Locale.ROOT);
            if (name.equals("flatout2.exe")) loose = true;
            else if (child.isDirectory() || name.endsWith(".zip") || name.endsWith(".bin"))
                result.add(child);
        }
        result.sort(Comparator.comparing(File::getName, String.CASE_INSENSITIVE_ORDER));
        if (loose) result.add(0, dir);
        return result;
    }

    private final EnumMap<Part, Source> files = new EnumMap<>(Part.class);
    private Source cabinet, bin;

    private void extract(GameImport job) throws IOException {
        if (bin != null && !files.containsKey(Part.EXE)) unpack(bin, job);
        else job.folder(files, cabinet);
    }

    private void add(String name, int depth, Source src) throws IOException {
        Part part = Part.find(name);
        if (depth == 0 && part != null) {
            if (files.put(part, src) != null) throw new Failure(Problem.AMBIGUOUS, name);
        } else if (CAB.equalsIgnoreCase(name)) {
            cabinet = src;
        } else if (depth == 0 && name.toLowerCase(Locale.ROOT).endsWith("-1.bin")) {
            if (bin != null) throw new Failure(Problem.AMBIGUOUS, name);
            bin = src;
        }
    }

    private static boolean redist(String name, int depth) {
        return (depth == 0 && "__redist".equalsIgnoreCase(name)) ||
                (depth == 1 && "DirectX".equalsIgnoreCase(name));
    }

    private void list(File dir, int depth) throws IOException {
        File[] children = dir.listFiles();
        if (children == null) throw new IOException();
        for (File child : children) {
            String name = child.getName();
            if (child.isFile()) add(name, depth, () -> new FileInputStream(child));
            else if (redist(name, depth)) list(child, depth + 1);
        }
    }

    private void list(ContentResolver resolver, Uri tree, String parent, int depth) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
        String[] projection = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE};
        try (Cursor cursor = resolver.query(children, projection, null, null, null)) {
            if (cursor == null) throw new IOException();
            while (cursor.moveToNext()) {
                String id = cursor.getString(0), name = cursor.getString(1);
                if (id == null || name == null) continue;
                if (Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    if (redist(name, depth)) list(resolver, tree, id, depth + 1);
                } else {
                    Uri uri = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                    add(name, depth, () -> open(resolver, uri));
                }
            }
        }
    }
}
