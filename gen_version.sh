#!/bin/sh

date=$(date -R)
hash=UNKNOWN
branch=UNKNOWN
repo=UNKNOWN

# gather git metadata
hash=$(git rev-parse --short HEAD)
ref=$(git symbolic-ref -q HEAD || true)

if test -n "$ref"
then
    branch=$(echo "$ref" | sed -E 's|^refs/heads/||')
    upstream=$(git for-each-ref --format='%(upstream:short)' "$ref")
else
    # detached HEAD (e.g. a checked out tag)
    branch=$(git describe --tags --exact-match 2>/dev/null || echo detached)
    upstream=
fi

if ! test -z "$(git status --porcelain)"
then
    hash="$hash (dirty)"
fi

if ! test -z "$upstream"
then
    short_repo=$(echo $upstream |  sed -E "s|/$branch$||")
    repo=$(git config remote.$short_repo.url)
elif test -z "$ref"
then
    repo=$(git config remote.origin.url || echo UNKNOWN)
fi

# save a new version_info.h
cat <<OUT
#ifndef __VERSION_H__
#define __VERSION_H__
#define VERSION_DATE "$date"
#define VERSION_HASH "$hash"
#define VERSION_BRANCH "$branch"
#define VERSION_REPO "$repo"
#endif
OUT

