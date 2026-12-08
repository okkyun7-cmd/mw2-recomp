package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.io.OutputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import java.security.MessageDigest

/**
 * Why a disc image is refused, kind by kind (DiscRefusal): an image that is
 * gone, one whose permission is, one that fails while it is read, a storage
 * that is full, a file that is no disc image of the game, a disc of a version
 * this app has no game code for, and an executable that has the supported
 * version but not the disc's bytes. The images are made here, a small disc
 * (XDVDFS) with the executables at its root: a console's own are the
 * player's and no test's fixture.
 */
class DiscRefusalTest {
    @get:Rule
    val folder = TemporaryFolder()

    private val sector = 2048

    /** An executable's header as far as its version: the execution info says { media id, version, base version, title id }. */
    private fun xex(version: Int, padding: Int = 0): ByteArray {
        val data = ByteBuffer.allocate(0x60 + padding).order(ByteOrder.BIG_ENDIAN)
        data.putInt(0, 0x58455832) // "XEX2"
        data.putInt(20, 1) // one optional header
        data.putInt(24, 0x00040006) // execution info
        data.putInt(28, 0x40) // where it is
        data.putInt(0x40, 0x2C8C0267) // media id
        data.putInt(0x44, version)
        data.putInt(0x48, version) // base version
        data.putInt(0x4C, 0x41560817) // title id
        return data.array()
    }

    private fun sha256(data: ByteArray): String =
        MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }

    private fun put(image: ByteArray, at: Int, value: Int) {
        for (i in 0 until 4) image[at + i] = (value shr (8 * i)).toByte()
    }

    private fun put16(image: ByteArray, at: Int, value: Int) {
        image[at] = value.toByte()
        image[at + 1] = (value shr 8).toByte()
    }

    /** A disc image with [files] at its root. */
    private fun disc(vararg files: Pair<String, ByteArray>): File {
        val rootSector = 40
        val firstData = 48
        val image = ByteArray((firstData + files.sumOf { (it.second.size + sector - 1) / sector } + 1) * sector)
        DiscImage.MAGIC.copyInto(image, 32 * sector)
        put(image, 32 * sector + DiscImage.MAGIC.size, rootSector)
        put(image, 32 * sector + DiscImage.MAGIC.size + 4, sector)
        var at = 0
        var next = firstData
        files.forEachIndexed { index, (name, content) ->
            val length = 14 + name.length
            val width = (length + 3) / 4 * 4
            val last = index == files.size - 1
            val entry = rootSector * sector + at
            put16(image, entry, 0)
            put16(image, entry + 2, if (last) 0 else (at + width) / 4)
            put(image, entry + 4, next)
            put(image, entry + 8, content.size)
            image[entry + 12] = 0x80.toByte()
            image[entry + 13] = name.length.toByte()
            name.toByteArray(Charsets.ISO_8859_1).copyInto(image, entry + 14)
            content.copyInto(image, next * sector)
            next += (content.size + sector - 1) / sector
            at += width
        }
        return folder.newFile().also { it.writeBytes(image) }
    }

    private fun channel(file: File): FileChannel = RandomAccessFile(file, "r").channel

    private fun title(content: ByteArray, versions: List<Long>, name: String = "default.xex") =
        GameBuild.FromDisc("tu0", name, listOf(sha256(content)), versions)

    private fun kept() = folder.newFolder()

    /** What taking [titles] from [image] throws; fails when it throws nothing. */
    private fun refusal(
        image: File,
        titles: List<GameBuild.FromDisc>,
        into: File = kept(),
        open: (File) -> OutputStream = { it.outputStream() },
    ): DiscRefusal {
        try {
            channel(image).use { GameBuild.takeAll(it, titles, open) { title -> File(into, title.executable) } }
        } catch (refusal: DiscRefusal) {
            return refusal
        }
        fail("the image was taken")
        throw IllegalStateException()
    }

    // ---- what was taken -------------------------------------------------------

    @Test
    fun aSupportedDiscIsTakenAndNothingIsLeftBeside() {
        val game = xex(10)
        val multiplayer = xex(10, 16)
        val image = disc("default.xex" to game, "default_mp.xex" to multiplayer)
        val into = kept()
        val titles = listOf(title(game, listOf(10)), title(multiplayer, listOf(10), "default_mp.xex"))
        channel(image).use { GameBuild.takeAll(it, titles) { title -> File(into, title.executable) } }
        assertEquals(sha256(game), sha256(File(into, "default.xex").readBytes()))
        assertEquals(sha256(multiplayer), sha256(File(into, "default_mp.xex").readBytes()))
        // Each executable keeps the note [GameBuild.take] writes beside it: the
        // hash it verified, and the size and the time it was written then,
        // for [GameBuild.isKept].
        assertEquals(setOf("default.xex", "default.xex.sha", "default_mp.xex", "default_mp.xex.sha"),
            into.list().orEmpty().toSet())
        val note = File(into, "default.xex.sha").readText().split(" ")
        assertEquals(listOf(sha256(game), game.size.toString(), File(into, "default.xex").lastModified().toString()), note)
    }

    // ---- the note beside a kept executable ------------------------------------

    /** One executable taken from a disc into a folder of its own: its title, the file and its note. */
    private fun takenOne(): Triple<GameBuild.FromDisc, File, ByteArray> {
        val game = xex(10, 4096)
        val title = title(game, listOf(10))
        val into = kept()
        channel(disc("default.xex" to game)).use { GameBuild.takeAll(it, listOf(title)) { t -> File(into, t.executable) } }
        return Triple(title, File(into, "default.xex"), game)
    }

    @Test
    fun aKeptExecutableIsTakenOnItsNoteWhileItIsAsItWas() {
        val (title, file, _) = takenOne()
        assertTrue(GameBuild.isKept(file, title, trustSidecar = true))
        // Believed: a note that says what the file is, and that is of its size and time, is not checked by
        // reading the file. A note of a hash the build does not take, on a file the same size and time as it
        // says, is no note of a supported build.
        GameBuild.sidecar(file).writeText("${"0".repeat(64)} ${file.length()} ${file.lastModified()}")
        assertTrue("the file itself is the supported one and is hashed when the note is no good", GameBuild.isKept(file, title, true))
        assertEquals("and its note is made again", listOf(sha256(file.readBytes()), file.length().toString(), file.lastModified().toString()),
            GameBuild.sidecar(file).readText().split(" "))
    }

    @Test
    fun anExecutableChangedAfterItsNoteWasWrittenIsCaughtWhateverItsSize() {
        val (title, file, game) = takenOne()
        val written = file.lastModified()
        // Another build's bytes, the same size: the note says the file is the supported one.
        val other = game.copyOf().also { it[it.size - 1] = (it[it.size - 1] + 1).toByte() }
        file.writeBytes(other)
        file.setLastModified(written + 5000)
        assertEquals("the same size", game.size.toLong(), file.length())
        assertFalse("written after its note, it is hashed on the note's trust too", GameBuild.isKept(file, title, trustSidecar = true))
        assertFalse(GameBuild.isKept(file, title, trustSidecar = false))
        // A longer or a shorter file is not the noted size.
        file.writeBytes(game)
        file.setLastModified(written)
        assertTrue("put back as it was, it is the supported one", GameBuild.isKept(file, title, true))
        file.appendBytes(byteArrayOf(0))
        file.setLastModified(written)
        assertFalse("a byte longer, the time put back", GameBuild.isKept(file, title, true))
    }

    @Test
    fun theBuildReadsTheExecutableWhateverItsNoteSays() {
        val (title, file, game) = takenOne()
        val written = file.lastModified()
        // The one change a note cannot see: the same size, and the time put back by whoever changed it. The
        // screens that only ask whether the executable is there are not told; the build, which depends on
        // every byte, reads and hashes it and is.
        val other = game.copyOf().also { it[it.size - 1] = (it[it.size - 1] + 1).toByte() }
        file.writeBytes(other)
        file.setLastModified(written)
        assertTrue("the note is believed while the file looks as it did", GameBuild.isKept(file, title, trustSidecar = true))
        assertFalse("verified, it is not the supported build", GameBuild.isKept(file, title, trustSidecar = false))
    }

    @Test
    fun anExecutableKeptBeforeNotesWasHashedOnceAndThenHasOne() {
        val (title, file, game) = takenOne()
        GameBuild.sidecar(file).delete()
        assertTrue(GameBuild.isKept(file, title, true))
        assertEquals(listOf(sha256(game), game.size.toString(), file.lastModified().toString()), GameBuild.sidecar(file).readText().split(" "))
        // The first form of the note (the hash and the size, no time) is not believed, and is made again.
        GameBuild.sidecar(file).writeText("${sha256(game)} ${game.size}")
        assertTrue(GameBuild.isKept(file, title, true))
        assertEquals(3, GameBuild.sidecar(file).readText().split(" ").size)
        // A note that is no note.
        GameBuild.sidecar(file).writeText("not a note")
        assertTrue(GameBuild.isKept(file, title, true))
        // No file, no executable.
        file.delete()
        assertFalse(GameBuild.isKept(file, title, true))
    }

    @Test
    fun aNoteLeftBehindIsReplacedByTheNewOneAndARefusedDiscLeavesWhatWasKept() {
        val game = xex(10, 4096)
        val title = title(game, listOf(10))
        val into = kept()
        val target = File(into, "default.xex")
        // A note with no file (File.renameTo replaces on Android, as rename(2) does, and not on the Windows
        // JDK these tests run on, so the file is not laid down first): it is gone before the new file is
        // in place and is not what is left beside it.
        GameBuild.sidecar(target).writeText("${"a".repeat(64)} 1 2")
        channel(disc("default.xex" to game)).use { GameBuild.takeAll(it, listOf(title)) { t -> File(into, t.executable) } }
        assertEquals(sha256(game), sha256(target.readBytes()))
        assertEquals(listOf(sha256(game), game.size.toString(), target.lastModified().toString()), GameBuild.sidecar(target).readText().split(" "))
        // A refused disc leaves what was kept and its note as they were.
        val noted = GameBuild.sidecar(target).readText()
        val refused = refusal(disc("default.xex" to xex(21)), listOf(title), into)
        assertTrue(refused is DiscRefusal.UnsupportedVersion)
        assertEquals(sha256(game), sha256(target.readBytes()))
        assertEquals(noted, GameBuild.sidecar(target).readText())
        assertEquals(setOf("default.xex", "default.xex.sha"), into.list().orEmpty().toSet())
    }

    // ---- the executables copied at once ---------------------------------------

    @Test
    fun executablesTakenAtOnceAreEachWhatTheDiscHas() {
        // More than the buffer (4 MB) each, and more of them than the pool has threads (4).
        val files = (1..6).map { number -> "default_$number.xex" to xex(10, 5_000_000 + number * 12_345) }
        val image = disc(*files.toTypedArray())
        val titles = files.map { (name, content) -> title(content, listOf(10), name) }
        val into = kept()
        channel(image).use { GameBuild.takeAll(it, titles) { t -> File(into, t.executable) } }
        for ((name, content) in files) {
            assertEquals(name, sha256(content), sha256(File(into, name).readBytes()))
            assertTrue(name, GameBuild.isKept(File(into, name), titles.first { it.executable == name }, true))
        }
        assertEquals(files.size * 2, into.list().orEmpty().size)
    }

    @Test
    fun ofSeveralRefusedExecutablesTheFirstListedIsToldAndNoCopyIsLeftWriting() {
        val first = xex(21, 3000)
        val second = xex(22, 3000)
        val good = xex(10, 9_000_000)
        val image = disc("default.xex" to first, "default_mp.xex" to second, "default_zm.xex" to good)
        val titles = listOf(
            title(xex(10, 3000), listOf(10), "default.xex"),
            title(xex(10, 3001), listOf(10), "default_mp.xex"),
            title(good, listOf(10), "default_zm.xex"),
        )
        val into = kept()
        val refused = refusal(image, titles, into)
        // The first of the list, whichever copy came to its end first.
        assertTrue(refused is DiscRefusal.UnsupportedVersion)
        assertEquals("default.xex", (refused as DiscRefusal.UnsupportedVersion).executable)
        assertEquals(21L, refused.found)
        // Waited for: every copy has ended and cleared its .part. What passed is kept, with its note.
        assertEquals(setOf("default_zm.xex", "default_zm.xex.sha"), into.list().orEmpty().toSet())
        assertEquals(sha256(good), sha256(File(into, "default_zm.xex").readBytes()))
    }

    @Test
    fun aFullStorageFailsEveryCopyAndLeavesNothingWhenSeveralAreCopiedAtOnce() {
        val files = (1..3).map { number -> "default_$number.xex" to xex(10, 4_500_000 + number) }
        val image = disc(*files.toTypedArray())
        val titles = files.map { (name, content) -> title(content, listOf(10), name) }
        val into = kept()
        val full = refusal(image, titles, into) { throw IOException("write failed: ENOSPC (No space left on device)") }
        assertTrue(full is DiscRefusal.NoSpace)
        assertEquals(files.sumOf { it.second.size }.toLong(), (full as DiscRefusal.NoSpace).needed)
        assertEquals(emptyList<String>(), into.list().orEmpty().toList())
    }

    // ---- an image that cannot be read -----------------------------------------

    @Test
    fun anImageThatIsGoneIsMissing() {
        val gone = FileNotFoundException("/storage/emulated/0/Download/mw2.iso: open failed: ENOENT (No such file or directory)")
        assertEquals(DiscRefusal.Reason.MISSING, DiscRefusal.unreadable(gone).reason)
    }

    @Test
    fun aDocumentTheProviderHasNoFileForIsMissing() {
        assertEquals(DiscRefusal.Reason.MISSING, DiscRefusal.unreadable(FileNotFoundException("the provider has no file")).reason)
    }

    @Test
    fun anImageThePermissionIsGoneForSaysSoWhetherTheSystemThrowsOrWords() {
        val revoked = SecurityException("Permission Denial: opening provider com.android.externalstorage.documents")
        assertEquals(DiscRefusal.Reason.PERMISSION, DiscRefusal.unreadable(revoked).reason)
        // A file the app may no longer open is a FileNotFoundException that says so; not mistaken for one that is gone.
        val denied = FileNotFoundException("/storage/0000-0000/mw2.iso: open failed: EACCES (Permission denied)")
        assertEquals(DiscRefusal.Reason.PERMISSION, DiscRefusal.unreadable(denied).reason)
    }

    @Test
    fun aFailureWhileReadingIsNotTakenForAMissingFile() {
        val failing = IOException("pread failed: EIO (I/O error)")
        val refusal = DiscRefusal.unreadable(failing)
        assertEquals(DiscRefusal.Reason.IO, refusal.reason)
        assertTrue(refusal.cause === failing)
    }

    @Test
    fun aCloudDocumentThatCannotBeReadAtPositionsIsToldApart() {
        assertEquals(DiscRefusal.Reason.NOT_SEEKABLE, DiscRefusal.unreadable(IOException("pread failed: ESPIPE (Illegal seek)")).reason)
    }

    @Test
    fun anImageThatFailsWhileItsHeaderIsReadIsUnreadableAndNoDiscImage() {
        val image = disc("default.xex" to xex(10))
        val closed = channel(image).also { it.close() }
        val refusal = try {
            DiscImage(closed)
            fail("the closed image was read")
            return
        } catch (refusal: DiscRefusal) {
            refusal
        }
        assertTrue(refusal is DiscRefusal.Unreadable)
        assertEquals(DiscRefusal.Reason.IO, (refusal as DiscRefusal.Unreadable).reason)
    }

    @Test
    fun anImageThatFailsWhileAnExecutableIsCopiedIsUnreadable() {
        val game = xex(10)
        val image = disc("default.xex" to game)
        val source = channel(image)
        // The image reads as far as its folder; where the executable is, the card fails.
        val failing = object : FileChannel() {
            override fun read(dst: ByteBuffer, position: Long): Int {
                if (position >= 48L * sector) throw IOException("pread failed: EIO (I/O error)")
                return source.read(dst, position)
            }
            override fun read(dst: ByteBuffer) = source.read(dst)
            override fun read(dsts: Array<ByteBuffer>, offset: Int, length: Int) = source.read(dsts, offset, length)
            override fun write(src: ByteBuffer) = throw UnsupportedOperationException()
            override fun write(srcs: Array<ByteBuffer>, offset: Int, length: Int) = throw UnsupportedOperationException()
            override fun position() = source.position()
            override fun position(newPosition: Long): FileChannel {
                source.position(newPosition)
                return this
            }
            override fun size() = source.size()
            override fun truncate(size: Long) = throw UnsupportedOperationException()
            override fun force(metaData: Boolean) = Unit
            override fun transferTo(position: Long, count: Long, target: java.nio.channels.WritableByteChannel) = 0L
            override fun transferFrom(src: java.nio.channels.ReadableByteChannel, position: Long, count: Long) = 0L
            override fun write(src: ByteBuffer, position: Long) = throw UnsupportedOperationException()
            override fun map(mode: MapMode, position: Long, size: Long) = throw UnsupportedOperationException()
            override fun lock(position: Long, size: Long, shared: Boolean) = throw UnsupportedOperationException()
            override fun tryLock(position: Long, size: Long, shared: Boolean) = throw UnsupportedOperationException()
            override fun implCloseChannel() = source.close()
        }
        val into = kept()
        val refusal = try {
            failing.use { GameBuild.takeAll(it, listOf(title(game, listOf(10)))) { title -> File(into, title.executable) } }
            fail("the image was taken")
            return
        } catch (refusal: DiscRefusal) {
            refusal
        }
        assertEquals(DiscRefusal.Reason.IO, (refusal as DiscRefusal.Unreadable).reason)
        assertEquals(emptyList<String>(), into.list().orEmpty().toList())
    }

    // ---- the storage is full --------------------------------------------------

    @Test
    fun aFullStorageSaysHowMuchTheExecutablesNeed() {
        val game = xex(10, 3000)
        val multiplayer = xex(10, 5000)
        val image = disc("default.xex" to game, "default_mp.xex" to multiplayer)
        val titles = listOf(title(game, listOf(10)), title(multiplayer, listOf(10), "default_mp.xex"))
        val into = kept()
        val full = refusal(image, titles, into) { throw IOException("write failed: ENOSPC (No space left on device)") }
        assertTrue(full is DiscRefusal.NoSpace)
        assertEquals((game.size + multiplayer.size).toLong(), (full as DiscRefusal.NoSpace).needed)
        assertEquals(emptyList<String>(), into.list().orEmpty().toList())
    }

    @Test
    fun aWriteThatFailsOtherwiseIsNotCalledAFullStorage() {
        val game = xex(10)
        val image = disc("default.xex" to game)
        try {
            channel(image).use {
                GameBuild.takeAll(it, listOf(title(game, listOf(10))), { throw IOException("Read-only file system") }) { t -> File(kept(), t.executable) }
            }
            fail("the image was taken")
        } catch (error: DiscRefusal) {
            fail("a read-only store was told as $error")
        } catch (error: IOException) {
            assertEquals("Read-only file system", error.message)
        }
        assertFalse(DiscRefusal.isNoSpace(IOException("Read-only file system")))
        assertTrue(DiscRefusal.isNoSpace(IOException("write failed", IOException("ENOSPC (No space left on device)"))))
    }

    // ---- not a disc image of this game ----------------------------------------

    @Test
    fun aFileThatIsNoDiscImageIsNotThisGame() {
        val notes = folder.newFile().also { it.writeBytes("not an Xbox 360 disc, only some text".toByteArray()) }
        assertTrue(refusal(notes, listOf(title(xex(10), listOf(10)))) is DiscRefusal.NotThisGame)
    }

    @Test
    fun aDiscWithoutTheExecutableIsNotThisGame() {
        val image = disc("default.xex" to xex(10))
        val missing = refusal(image, listOf(title(xex(10), listOf(10), "default_mp.xex")))
        assertTrue(missing is DiscRefusal.NotThisGame)
        assertTrue(missing.message!!.contains("default_mp.xex"))
    }

    @Test
    fun anExecutableThatIsNoExecutableIsNotThisGame() {
        val image = disc("default.xex" to "this is not an executable at all".toByteArray())
        assertTrue(refusal(image, listOf(title(xex(10), listOf(10)))) is DiscRefusal.NotThisGame)
    }

    // ---- the version ----------------------------------------------------------

    @Test
    fun aDiscOfAnotherVersionNamesTheVersionFoundAndTheOneSupported() {
        val image = disc("default.xex" to xex(21))
        val refused = refusal(image, listOf(title(xex(10), listOf(10))))
        assertTrue(refused is DiscRefusal.UnsupportedVersion)
        refused as DiscRefusal.UnsupportedVersion
        assertEquals("default.xex", refused.executable)
        assertEquals(21L, refused.found)
        assertEquals(listOf(10L), refused.supported)
        assertTrue(refused.message!!.contains("21") && refused.message!!.contains("10"))
    }

    @Test
    fun aVersionTheKitDoesNotKnowIsStillNamed() {
        val image = disc("default.xex" to xex(21))
        val refused = refusal(image, listOf(title(xex(10), emptyList()))) as DiscRefusal.UnsupportedVersion
        assertEquals(21L, refused.found)
        assertEquals(emptyList<Long>(), refused.supported)
    }

    @Test
    fun anExecutableOfTheSupportedVersionThatIsNotTheDiscsIsAltered() {
        // Version 10 is the supported one, so it is not another edition of the disc: the bytes are not the disc's.
        val image = disc("default.xex" to xex(10, 8))
        val refused = refusal(image, listOf(title(xex(10), listOf(10))))
        assertTrue(refused is DiscRefusal.Altered)
        assertEquals(10L, (refused as DiscRefusal.Altered).version)
    }

    @Test
    fun theVersionIsReadFromTheExecutionInfoWhereverItIs() {
        val file = folder.newFile().also { it.writeBytes(xex(0xA5)) }
        assertEquals(0xA5L, XexHeader.version(file))
        val big = folder.newFile().also { it.writeBytes(xex(-1)) }
        assertEquals(0xFFFFFFFFL, XexHeader.version(big))
    }

    @Test
    fun aFileThatIsNoExecutableHasNoVersion() {
        assertNull(XexHeader.version(folder.newFile().also { it.writeBytes(ByteArray(0)) }))
        assertNull(XexHeader.version(folder.newFile().also { it.writeBytes("XEX2".toByteArray()) }))
        assertNull(XexHeader.version(folder.newFile().also { it.writeBytes(ByteArray(200)) }))
        val noInfo = xex(10).also { it.fill(0, 24, 28) } // the execution info's key is gone
        assertNull(XexHeader.version(folder.newFile().also { it.writeBytes(noInfo) }))
        val pointsOutside = xex(10).also { it[31] = 0x7F } // where it is, past the file's end
        assertNull(XexHeader.version(folder.newFile().also { it.writeBytes(pointsOutside) }))
    }

    // ---- what is said ---------------------------------------------------------

    private fun said(refusal: DiscRefusal) = refusal.message("Modern Warfare 2", "mw2.iso", "USA/Europe") { "$it B" }

    @Test
    fun eachKindHasItsOwnSentence() {
        val cause = IOException("pread failed: EIO (I/O error)")
        val all = listOf(
            said(DiscRefusal.Unreadable(DiscRefusal.Reason.MISSING, cause)),
            said(DiscRefusal.Unreadable(DiscRefusal.Reason.PERMISSION, cause)),
            said(DiscRefusal.Unreadable(DiscRefusal.Reason.IO, cause)),
            said(DiscRefusal.NoSpace(1, cause)),
            said(DiscRefusal.NotThisGame("no")),
            said(DiscRefusal.UnsupportedVersion("default.xex", 21, listOf(10))),
            said(DiscRefusal.Altered("default.xex", 10)),
        )
        assertEquals(all.size, all.map { it.id }.toSet().size)
        // The disc of another version is not told as any other kind: it names no unreadable file or full storage.
        assertNotEquals(R.string.setup_disc_not_image, said(DiscRefusal.UnsupportedVersion("default.xex", 21, listOf(10))).id)
    }

    @Test
    fun aUnreadableImageAsksToPickItAgainAndSaysWhetherItsPermissionIsLost() {
        val cause = IOException("pread failed: EIO (I/O error)")
        val gone = said(DiscRefusal.Unreadable(DiscRefusal.Reason.MISSING, cause))
        assertEquals(R.string.setup_disc_lost, gone.id)
        assertEquals(listOf<Any>("mw2.iso"), gone.args)
        val denied = said(DiscRefusal.Unreadable(DiscRefusal.Reason.PERMISSION, cause))
        assertEquals(R.string.setup_disc_permission, denied.id)
        assertEquals(listOf<Any>("mw2.iso"), denied.args)
        val failing = said(DiscRefusal.Unreadable(DiscRefusal.Reason.IO, cause))
        assertEquals(R.string.setup_disc_unreadable, failing.id)
        assertEquals(listOf<Any>("mw2.iso", "pread failed: EIO (I/O error)"), failing.args)
    }

    @Test
    fun aFullStorageSaysHowMuchIsNeeded() {
        val full = said(DiscRefusal.NoSpace(123_456_789, IOException("ENOSPC")))
        assertEquals(R.string.setup_disc_no_space, full.id)
        assertEquals(listOf<Any>("123456789 B"), full.args)
    }

    @Test
    fun aDiscOfAnotherVersionSaysTheVersionFoundAndTheOneSupported() {
        val another = said(DiscRefusal.UnsupportedVersion("default.xex", 21, listOf(2, 22)))
        assertEquals(R.string.setup_disc_version, another.id)
        assertEquals(listOf<Any>("Modern Warfare 2", 21L, "2 / 22"), another.args)
        val unknown = said(DiscRefusal.UnsupportedVersion("default.xex", 21, emptyList()))
        assertEquals(R.string.setup_disc_version_found, unknown.id)
        assertEquals(listOf<Any>("Modern Warfare 2", 21L), unknown.args)
    }

    @Test
    fun aDiscOfALaterBuildSaysItIsLaterAndWhichReleaseIsWanted() {
        // C0109: Modern Warfare 2 as a disc of executable version 14, where the app takes 10.
        val later = said(DiscRefusal.UnsupportedVersion("default.xex", 14, listOf(10)))
        assertEquals(R.string.setup_disc_version_newer, later.id)
        assertEquals(listOf<Any>("Modern Warfare 2", 14L, "10", "USA/Europe"), later.args)
        // Above every version the app takes, with several.
        assertEquals(R.string.setup_disc_version_newer, said(DiscRefusal.UnsupportedVersion("default.xex", 23, listOf(2, 22))).id)
    }

    @Test
    fun aDiscOfAnEarlierBuildSaysItIsEarlier() {
        val earlier = said(DiscRefusal.UnsupportedVersion("default.xex", 7, listOf(10)))
        assertEquals(R.string.setup_disc_version_older, earlier.id)
        assertEquals(listOf<Any>("Modern Warfare 2", 7L, "10", "USA/Europe"), earlier.args)
        assertEquals(R.string.setup_disc_version_older, said(DiscRefusal.UnsupportedVersion("default.xex", 1, listOf(2, 22))).id)
    }

    @Test
    fun aFileThatIsNoDiscOfTheGameKeepsTheOldSentence() {
        assertEquals(R.string.setup_disc_not_image, said(DiscRefusal.NotThisGame("no")).id)
        assertEquals(R.string.setup_disc_not_on_device, said(DiscRefusal.Unreadable(DiscRefusal.Reason.NOT_SEEKABLE, IOException("ESPIPE"))).id)
    }

    // ---- the log --------------------------------------------------------------

    @Test
    fun theLogLineNamesTheClassAndMessageOfWhatWasThrown() {
        val cause = FileNotFoundException("/sdcard/mw2.iso: open failed: ENOENT (No such file or directory)")
        val line = DiscRefusal.describe(DiscRefusal.unreadable(cause))
        assertTrue(line, line.startsWith("com.mw2.recomp.DiscRefusal\$Unreadable: "))
        assertTrue(line, line.contains("java.io.FileNotFoundException: /sdcard/mw2.iso: open failed: ENOENT (No such file or directory)"))
    }
}
