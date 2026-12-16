#!/usr/bin/env bash
# Fails if project code uses a standard library part that libstdc++ 12 lacks.
#
# GCC 12 on Ubuntu 22.04 is the minimum Linux (decision D8), and only Version
# CI compiles with it. Apple's libc++ has several C++23 parts that libstdc++
# gained in GCC 13 or later, so a use compiles here and fails at the next
# version run. This finds it at the commit (M1.12 task 3,
# docs/plugin/platforms-and-window.md).
#
#   tools/check-portability.sh              check libs/, plugin/ and tests/
#   tools/check-portability.sh FILE...      check these files
#
# It searches names, not meanings: comments are skipped, and a name may be
# split over lines. It can't see a part with no name of its own (a constexpr
# std::unique_ptr, std::expected's and_then). Such a part, and anything MSVC
# lacks, is still the version run's to find. When the minimum GCC goes up, take
# out what the new libstdc++ has:
# https://gcc.gnu.org/onlinedocs/libstdc++/manual/status.html
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

files=()
if [[ $# -gt 0 ]]; then
    files=("$@")
else
    # Tracked files and new ones not yet added, as tools/format.sh checks.
    while IFS= read -r f; do
        [[ -f "$f" ]] && files+=("$f")
    done < <(git ls-files --cached --others --exclude-standard -- \
        'libs/*.cpp' 'libs/*.hpp' 'libs/*.h' \
        'plugin/*.cpp' 'plugin/*.hpp' 'plugin/*.h' 'plugin/*.in' \
        'tests/*.cpp' 'tests/*.hpp' 'tests/*.h')
fi
if [[ ${#files[@]} -eq 0 ]]; then
    echo "check-portability: no files to check." >&2
    exit 2
fi

perl - "${files[@]}" <<'PERL'
use strict;
use warnings;

# Headers libstdc++ 12 doesn't have.
my $headers = join '|', qw(flat_map flat_set format generator mdspan print stdfloat text_encoding);

# Names under std::ranges:: and std::views:: (or std::ranges::views::).
my $ranges = join '|', qw(
    contains contains_subrange ends_with find_last find_last_if find_last_if_not
    fold_left fold_left_first fold_left_first_with_iter fold_left_with_iter
    fold_right fold_right_last iota range_adaptor_closure shift_left shift_right
    starts_with to);
my $views = join '|', qw(
    adjacent adjacent_transform as_const as_rvalue cartesian_product chunk
    chunk_by concat enumerate join_with pairwise pairwise_transform repeat slide
    stride zip zip_transform);

# Names under std:: (the calendar's and the time zones' under std::chrono::).
my $std = join '|', qw(
    basic_format_string bind_back flat_map flat_multimap flat_multiset flat_set
    format format_error format_string format_to format_to_n formatted_size
    formatter forward_like generator inout_ptr make_format_args mdspan out_ptr
    print println start_lifetime_as start_lifetime_as_array vformat);
my $chrono = join '|', qw(
    choose current_zone gps_clock locate_zone parse tai_clock time_zone utc_clock
    zoned_time);

my $pattern = qr{
      ^[ \t]*\#[ \t]*include[ \t]*<(?:$headers)>
    | \branges\s*::\s*(?:$ranges)\b
    | \bviews\s*::\s*(?:$views)\b
    | \bstd\s*::\s*(?:$std)\b
    | \bchrono\s*::\s*(?:$chrono)\b
}mx;

my $found = 0;
for my $file (@ARGV) {
    open my $in, '<', $file or die "check-portability: cannot read $file: $!\n";
    local $/;
    my $text = <$in>;
    close $in;
    next unless defined $text;
    # Comments out, their line breaks kept; strings matched first, so "//"
    # inside one starts no comment.
    $text =~ s{("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')|//[^\n]*|/\*.*?\*/}
              {defined $1 ? $1 : do { my $c = $&; $c =~ tr/\n//cd; $c }}gsex;
    while ($text =~ /$pattern/g) {
        my $line = 1 + (substr($text, 0, $-[0]) =~ tr/\n//);
        (my $what = $&) =~ s/\s+/ /g;
        $what =~ s/^ //;
        print STDERR "$file:$line: $what\n";
        ++$found;
    }
}
if ($found) {
    print STDERR "check-portability: libstdc++ 12 (GCC 12, the minimum Linux) doesn't have the parts above.\n";
    print STDERR "Use what it has, for example std::ranges::find(r, x) != r.end() for ranges::contains.\n";
    exit 1;
}
print "check-portability: OK (", scalar @ARGV, " files).\n";
PERL
