# Player and queue

`rv_player.h` reads and controls Apple's player and its queue. It is the core library `player`: import a call and the core loads the library with your extension. It takes 7.6 KB once for all extensions. For one value, such as whether music plays, the inline helpers of [`rv_media.h`](media.md) need no library.

Every call runs on the UI task and takes the player's lock itself. A call returns `RV_CONFLICT` while the library reloads, in disk mode and before the extension's [`ready`](modules.md#the-start).

## State

```c
struct rv_player_state state = {.size = sizeof state};
if (rv_player_get(&state) == RV_OK && state.status == RV_PLAYER_PLAYING)
    show(state.position_ms, state.duration_ms);
```

| Field | |
|---|---|
| `index`, `count` | the current entry's place in the play order, -1 without one, and the number of entries |
| `generation` | changes whenever an index may mean another entry |
| `position_ms`, `duration_ms` | of the current item |
| `volume` | 0 to 255 |
| `status` | `RV_PLAYER_STOPPED`, `RV_PLAYER_PLAYING` or `RV_PLAYER_PAUSED` |
| `shuffle`, `repeat` | how the queue plays now. Settings can say something else |
| `editable` | 0 for a queue the `rv_queue_` calls cannot change, such as Genius or a video playlist |

After a skip `position_ms` gives the old song's position until the new song sounds, less than a second.

`rv_player_item(index, item)` fills a [MediaItem](media.md), with -1 for the current one. Destroy it with `MediaItem_Destroy` whatever the call returned.

The cover of the current item is `rv_media_item_artwork(item)` drawn with [`rv_cover_get`](media.md#covers). Read the id when the screen opens and on the events `song` and `artwork`:

```c
static uint32_t artwork;

static void read_song(void)
{
    uint32_t item[MediaItem_bytes / 4];
    artwork = rv_player_item(-1, rv_media_item(item)) == RV_OK ? rv_media_item_artwork(item) : 0;
    MediaItem_Destroy(rv_media_item(item));
    rv_ui_invalidate(self, NULL);
}
```

## Control

| Call | |
|---|---|
| `rv_player_playing_set(self, playing)` | 0 pauses. 1 plays on, or starts a queue that waits |
| `rv_player_seek(self, ms)` | moves within the current item |
| `rv_player_skip(self, direction)` | what the Next (1) and Previous (-1) buttons do |
| `rv_player_order_set(self, shuffle, repeat)` | for this queue. The `_USER` values leave that part as it is |
| `rv_player_volume_set(self, level)` | the volume limit and the EU warning apply |

## Playing a list

`rv_player_play(self, list, options)` replaces the queue. `list` is a [selection](media.md#selections). `options` may be NULL: the list then plays from its first item with the user's Shuffle and Repeat.

```c
struct rv_player_options options = {
    .size = sizeof options,
    .start = 3,
    .shuffle = RV_PLAYER_SHUFFLE_OFF,
};
int result = rv_player_play(self, list, &options);
```

- With shuffle and a `start`, that item plays first and the others follow in random order. `RV_PLAYER_START_ANY` starts with a random one.
- `exact_order` with shuffle keeps the order of the list and shows the queue as shuffled. Turning Shuffle off then gives the order the songs were added in, which is that same order.
- `paused` loads the song and leaves it paused. Now Playing shows it at `position_ms`.
- Videos are left out. A video at `start` returns `RV_UNSUPPORTED` and the old queue stays.

## Changing the queue

An index is a place in the play order. The next entry is `state.index + 1`.

| Call | |
|---|---|
| `rv_queue_insert(self, items, at, flags, generation, &first_id)` | puts a selection at `at`, `RV_QUEUE_NEXT` or `RV_QUEUE_END` |
| `rv_queue_remove(self, index, count, generation)` | removes entries. When the current one is among them, the next one that stays plays, or waits when paused |
| `rv_queue_move(self, from, to, generation)` | moves one entry. `to` is its place afterwards, `RV_QUEUE_NEXT` or `RV_QUEUE_END` |
| `rv_queue_clear(self, generation)` | removes everything after the current entry |
| `rv_queue_play(self, index, position_ms, generation)` | plays an entry. The queue stays |
| `rv_queue_entry_get(index, &entry)` | the entry's id and flags |
| `rv_queue_index_of(id, &index, &generation)` | where an entry is now |

A change takes the `generation` its index was read with. It returns `RV_CONFLICT` when the queue has changed since: read again and look for the entry by its id. `rv_queue_clear` and an insert at `RV_QUEUE_NEXT` or `RV_QUEUE_END` also take generation 0.

```c
/* The entry the user marked plays next. */
uint32_t index, generation;
if (rv_queue_index_of(marked, &index, &generation) == RV_OK)
    result = rv_queue_move(self, index, RV_QUEUE_NEXT, generation);
```

- An insert into an empty player builds a queue that waits. The Play button starts it.
- Audiobooks, iTunes U and videos are left out of an insert. `RV_UNSUPPORTED` means nothing was left.
- With `RV_QUEUE_ONCE` an entry leaves the queue after the player has moved on from it.
- `rv_queue_index_of` walks the queue. Do not call it from a draw callback.

A change made right after a song has started waits until the song has loaded. A hard disk that has to spin up makes that a second or more.

## The library

`rv_media_records_get(&records)` gives the first record of the music library. `rv_media_record_next` leads on, and `rv_media_record_item` turns a record into an item. A record is valid while `library_generation` stays the same.

`rv_media_selection_records(self, list, count, library_generation, &selection)` makes a selection of the records you collected, for `rv_player_play` and `rv_queue_insert`.

## Results

| Returns | When |
|---|---|
| `RV_OK` | done |
| `RV_CONFLICT` | the library is busy, the iPod is starting, or `generation` has passed |
| `RV_NOT_FOUND` | nothing plays, or the entry has left the queue |
| `RV_READ_ONLY` | the queue cannot be changed |
| `RV_UNSUPPORTED` | nothing in the selection can play, or the queue's order is fixed |
| `RV_NO_MEMORY` | an insert leaves the queue as it was, `rv_player_play` leaves it empty |
| `RV_BAD_ARGUMENT` | an index beyond the queue, a missing `size` or an option that does not exist |

The play options and play-once entries follow RenewOS by Gabe Chantayan. The exact order and the paused start follow Resume on Restart by mooseses.
