// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.zip.GZIPOutputStream;

/** One writer, on the receiver thread. Each checkpoint appends a complete gzip member. */
final class Session {
    static final String EXT = ".jsonl.gz";
    private static final long FREE = 64L << 20;
    private static final DateTimeFormatter DATE =
            DateTimeFormatter.ofPattern("uuuuMMdd-HHmmss-SSS'Z'").withZone(ZoneOffset.UTC);
    final File file;
    private final FileOutputStream disk;
    private final ByteArrayOutputStream block = new ByteArrayOutputStream(65536);
    private Writer writer;
    private int chars;

    Session(File dir, long now) throws IOException { this(dir, now, false); }

    Session(File dir, long now, boolean trial) throws IOException { this(dir, now, trial, false); }

    Session(File dir, long now, boolean trial, boolean bursts) throws IOException {
        this(dir, now, trial ? "-trial" : bursts ? "-requests" : "");
    }

    Session(File dir, long now, String suffix) throws IOException {
        if (dir.getUsableSpace() < FREE) throw new IOException("Storage low");
        file = new File(dir, "rail-" + DATE.format(Instant.ofEpochMilli(now))
                + suffix + EXT + ".part");
        if (!file.createNewFile()) throw new IOException("Session already exists");
        disk = new FileOutputStream(file);
    }

    void line(String json) throws IOException {
        if (writer == null) writer = new BufferedWriter(
                new OutputStreamWriter(new GZIPOutputStream(block), StandardCharsets.UTF_8));
        writer.write(json);
        writer.write('\n');
        chars += json.length();
        if (chars >= 1024 * 1024) checkpoint();
    }

    void checkpoint() throws IOException {
        if (writer == null) return;
        writer.close();
        writer = null;
        if (file.getUsableSpace() < FREE) throw new IOException("Storage low");
        block.writeTo(disk);
        disk.getFD().sync();
        block.reset();
        chars = 0;
    }

    void complete() throws IOException {
        checkpoint();
        disk.close();
        if (!file.renameTo(new File(file.getParentFile(), file.getName().replace(".part", ""))))
            throw new IOException("Close failed");
    }

    void abort() {
        try { if (writer != null) writer.close(); } catch (IOException ignored) {}
        try { disk.close(); } catch (IOException ignored) {}
    }
}
