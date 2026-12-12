#include <memory>
#include "InputHelper/ProcessingControl.h"
#include <algorithm>

#include "XGD.h"
#include "AvlTree/AvlTree.h"

void AvlTree::generate_from_filesystem(const std::filesystem::path& in_directory, Node** dir_node) 
{
    for (const auto& entry : std::filesystem::directory_iterator(in_directory))
    {
        ProcessingControl::check_current();
        const auto& entry_path = entry.path();
        const auto& entry_filename = entry_path.filename().string();

        auto owned_node = std::make_unique<Node>(entry_filename);
        Node* current_node = owned_node.get();
        current_node->path = std::filesystem::absolute(entry_path);

        if (std::filesystem::is_directory(entry_path)) 
        {
            generate_from_filesystem(entry_path, &current_node->subdirectory);

            if (!current_node->subdirectory) 
            {
                current_node->subdirectory = EMPTY_SUBDIRECTORY;
            }
        } 
        else if (std::filesystem::is_regular_file(entry_path)) 
        {
            if (std::filesystem::file_size(entry_path) > UINT32_MAX) 
            {
                XGDLog(Error) << "Warning: File size exceeds maximum allowed in XISO format:.\nSkipping: " << entry_path.string() << "\n";
                continue;
            }

            current_node->file_size = static_cast<uint32_t>(std::filesystem::file_size(entry_path));

            total_bytes_ += current_node->file_size;
            ++total_files_;
        } 
        else 
        {
            continue;
        }

        if (insert_node(dir_node, current_node) == AvlTree::Result::Error) 
        {
            throw XGDException(ErrCode::AVL_INSERT, HERE(), entry_path.string());
        }
        owned_node.release();
    }
}

void AvlTree::generate_from_directory_entries(std::vector<Xiso::DirectoryEntry>& directory_entries, Node** dir_node) 
{
    for (auto it = directory_entries.begin(); it != directory_entries.end(); )
    {
        ProcessingControl::check_current();
        auto owned_node = std::make_unique<Node>(it->filename);
        Node* current_node = owned_node.get();
        current_node->old_start_sector = it->header.start_sector;
        current_node->file_size = it->header.file_size;
        current_node->path = it->path;

        if (it->header.attributes & Xiso::ATTRIBUTE_DIRECTORY) 
        {
            std::vector<Xiso::DirectoryEntry> subdirectory_entries;
            const std::filesystem::path current_path = it->path;

            // Create a new vector of entries that are children of the current directory
            // Delete those entries from the original vector so they're not processed again
            auto end_it = std::remove_if(it + 1, directory_entries.end(),
                                        [&](const Xiso::DirectoryEntry& entry) 
                                        {
                                            // Match complete path components, not filename prefixes.
                                            const auto mismatch = std::mismatch(
                                                current_path.begin(), current_path.end(),
                                                entry.path.begin(), entry.path.end());
                                            if (mismatch.first == current_path.end() && mismatch.second != entry.path.end()) 
                                            {
                                                subdirectory_entries.push_back(entry);
                                                return true;
                                            }
                                            return false;
                                        });

            directory_entries.erase(end_it, directory_entries.end());

            // Call itself again with just the child entries
            if (subdirectory_entries.size() > 0) 
            {
                generate_from_directory_entries(subdirectory_entries, &current_node->subdirectory);
            }

            if (!current_node->subdirectory) 
            {
                current_node->subdirectory = EMPTY_SUBDIRECTORY;
            }
        } 
        else
        {
            // A zero-byte file still needs a directory entry, but no data sectors.
            total_bytes_ += current_node->file_size;
            ++total_files_;
        }

        if (insert_node(dir_node, current_node) == AvlTree::Result::Error) 
        {
            throw XGDException(ErrCode::AVL_INSERT, HERE(), "Entry path: " + it->path.string() + " Filename: " + current_node->filename);
        }

        owned_node.release();
        ++it;
    }
}
