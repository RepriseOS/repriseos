/* SPDX-License-Identifier: GPL-3.0-only */

/* Apple's screen of each media list. */

#include "medialist.h"

const struct list_kind list_kinds[] = {
    [RV_MEDIA_LIST_SONGS] = {RES_MediaLists_Songs_Screen,
                             RES_MediaLists_Songs_Plain_Layout,
                             SongListScreenController_screen_definition,
                             LIST_ITEMS | LIST_COUNTS_SHOWN},
    [RV_MEDIA_LIST_ALBUMS] = {RES_MediaLists_Albums_Screen,
                              RES_MediaLists_Albums_WithArtistName_Layout,
                              AlbumsScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_PODCAST_EPISODES] =
        {RES_MediaLists_PodcastEpisodes_Screen,
         RES_MediaLists_PodcastEpisodes_Plain_Layout,
         PodcastEpisodesScreenController_screen_definition, LIST_ITEMS},
    [RV_MEDIA_LIST_ARTISTS] = {RES_MediaLists_Artists_Screen, 0,
                               ArtistsScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_GENRES] = {RES_MediaLists_Genres_Screen, 0,
                              GenresScreenController_screen_definition, LIST_EVENT},
    [RV_MEDIA_LIST_COMPOSERS] = {RES_MediaLists_Composers_Screen, 0,
                                 ComposersScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_PLAYLISTS] = {RES_MediaLists_Playlists_Screen, 0,
                                 PlaylistsScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_PLAYLIST_CONTENTS] =
        {RES_MediaLists_NestedPlaylists_Screen, 0,
         NestedPlaylistsScreenController_screen_definition, LIST_COUNTS_SHOWN},
    [RV_MEDIA_LIST_PODCASTS] = {RES_MediaLists_Podcasts_Screen, 0,
                                PodcastsScreenController_screen_definition, LIST_EVENT},
    [RV_MEDIA_LIST_ITUNES_U] = {RES_MediaLists_iTunesU_Screen, 0,
                                ITunesUScreenController_screen_definition, LIST_EVENT},
    [RV_MEDIA_LIST_ITUNES_U_EPISODES] =
        {RES_MediaLists_iTunesUEpisodes_Screen, 0,
         ITunesUEpisodesScreenController_screen_definition, LIST_ITEMS},
    [RV_MEDIA_LIST_AUDIOBOOKS] = {RES_MediaLists_Audiobooks_Screen, 0,
                                  AudiobooksScreenController_screen_definition,
                                  LIST_ITEMS},
    [RV_MEDIA_LIST_AUDIOBOOK_CHAPTERS] =
        {RES_MediaLists_AudiobookChapters_Screen, 0,
         AudiobookChaptersScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_MOVIES] = {RES_MediaLists_Movies_Screen, 0,
                              MoviesScreenController_screen_definition, LIST_ITEMS},
    [RV_MEDIA_LIST_TV_SHOWS] = {RES_MediaLists_TVShows_Screen, 0,
                                TVShowsScreenController_screen_definition, 0},
    [RV_MEDIA_LIST_TV_SEASONS] = {RES_MediaLists_TVSeasons_Screen, 0,
                                  TVSeasonsScreenController_screen_definition,
                                  LIST_EVENT},
    [RV_MEDIA_LIST_TV_EPISODES] = {RES_MediaLists_TVEpisodes_Screen, 0,
                                   TVEpisodesScreenController_screen_definition,
                                   LIST_ITEMS},
    [RV_MEDIA_LIST_MUSIC_VIDEO_ARTISTS] = {RES_MediaLists_Artists_Screen, 0,
                                           ArtistsScreenController_screen_definition,
                                           0},
    [RV_MEDIA_LIST_MUSIC_VIDEOS] = {RES_MediaLists_Songs_Screen, 0,
                                    SongListScreenController_screen_definition,
                                    LIST_ITEMS | LIST_COUNTS_SHOWN},
    [RV_MEDIA_LIST_VIDEO_PLAYLISTS] = {RES_MediaLists_VideoPlaylists_Screen, 0,
                                       VideoPlaylistsScreenController_screen_definition,
                                       0},
    [RV_MEDIA_LIST_VIDEO_PLAYLIST_CONTENTS] =
        {RES_MediaLists_MixedVideoTracks_Screen, 0,
         NestedVideoPlaylistsScreenController_screen_definition, LIST_COUNTS_SHOWN},
};
