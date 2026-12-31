#pragma once

// A part of a source file, in seconds from its start. Empty = the whole file.
struct SourceRange
{
    double from = 0.0;
    double to = 0.0;

    bool empty() const { return to <= from; }
};
