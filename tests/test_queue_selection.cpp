#include "GUI/QueueSelection.h"
#include <iostream>
#include <vector>
#include <stdexcept>

struct Row {
    bool enabled{true};
    int result{0};
};

static void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

int main()
{
    try {
        std::vector<Row> rows(5);
        using Indices = std::vector<std::size_t>;
        require(QueueSelection::checked_rows(rows) == Indices{0,1,2,3,4}, "Default checked");
        rows[0].enabled = false;
        rows[2].enabled = false;
        rows[4].enabled = false;
        const auto batch = QueueSelection::checked_rows(rows);
        require(batch == Indices{1,3}, "Sparse checked rows must preserve original indices");
        rows[batch[0]].result = 1;
        rows[batch[1]].result = 2;
        require(rows[0].result == 0 && rows[1].result == 1 &&
                rows[2].result == 0 && rows[3].result == 2 &&
                rows[4].result == 0, "Results must map to checked rows only");
        for (auto& row : rows) row.enabled = false;
        require(QueueSelection::checked_rows(rows).empty(), "No checked rows");
        require(batch == Indices{1,3}, "Snapshot must remain unchanged");
        rows.push_back(Row{});
        require(QueueSelection::checked_rows(rows) == Indices{5}, "New rows are checked");
        rows.erase(rows.begin());
        require(QueueSelection::checked_rows(rows) == Indices{4}, "Removal reindexes selection");
        rows.clear();
        require(QueueSelection::checked_rows(rows).empty(), "Empty queue");
        std::cout << "PASS: checked queue selection and sparse result indices\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
