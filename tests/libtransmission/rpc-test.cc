// This file Copyright (C) 2013-2022 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <algorithm>
#include <array>
#include <cstddef> // size_t
#include <cstdint> // int64_t
#include <future>
#include <iterator> // std::inserter
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <libtransmission/transmission.h>
#include <libtransmission/file.h>
#include <libtransmission/rpcimpl.h>
#include <libtransmission/tr-strbuf.h>
#include <libtransmission/variant.h>

#include "gtest/gtest.h"
#include "libtransmission/quark.h"
#include "test-fixtures.h"

struct tr_session;

using namespace std::literals;

namespace libtransmission::test
{

using RpcTest = SessionTest;

namespace
{
[[nodiscard]] std::string makeRequest(tr_session* session, std::string_view const jsonreq)
{
    auto serde = tr_variant_serde::json().inplace();

    auto request = serde.parse(jsonreq);
    if (!request)
    {
        return {};
    }

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session,
        *request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    return serde.to_string(response);
}
} // namespace

TEST_F(RpcTest, EmptyRequest)
{
    static auto constexpr Request = ""sv;

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        Request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const* const result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    EXPECT_EQ(result, nullptr);
    auto const* const error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    auto const error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32700); // don't use constants here in case they are wrong
    auto const error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Parse error"sv);
    auto const id = response_map->value_if<std::nullptr_t>(TR_KEY_id);
    EXPECT_TRUE(id);
}

TEST_F(RpcTest, NotArrayOrObject)
{
    auto requests = std::vector<tr_variant>{};
    requests.emplace_back(12345);
    requests.emplace_back(0.5);
    requests.emplace_back("12345"sv);
    requests.emplace_back(nullptr);
    requests.emplace_back(true);

    for (auto& req : requests)
    {
        auto response = tr_variant{};
        tr_rpc_request_exec(
            session_,
            req,
            [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

        auto const* const response_map = response.get_if<tr_variant::Map>();
        ASSERT_NE(response_map, nullptr);
        auto const result = response_map->find(TR_KEY_result);
        EXPECT_EQ(result, std::end(*response_map));
        auto const* const error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
        ASSERT_NE(error, nullptr);
        auto const error_code = error->value_if<int64_t>(TR_KEY_code);
        ASSERT_TRUE(error_code);
        EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
        auto const error_message = error->value_if<std::string_view>(TR_KEY_message);
        ASSERT_TRUE(error_message);
        EXPECT_EQ(*error_message, "Invalid Request"sv);
        auto const error_data = error->find_if<tr_variant::Map>(TR_KEY_data);
        ASSERT_NE(error_data, nullptr);
        auto const error_string = error_data->value_if<std::string_view>(TR_KEY_error_string);
        ASSERT_TRUE(error_string);
        EXPECT_EQ(*error_string, "request must be an Array or Object"sv);
        auto const id = response_map->value_if<std::nullptr_t>(TR_KEY_id);
        EXPECT_TRUE(id);
    }
}

TEST_F(RpcTest, JsonRpcWrongVersion)
{
    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, "1.0");
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    request_map.try_emplace(TR_KEY_id, 12345);
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const result = response_map->find(TR_KEY_result);
    EXPECT_EQ(result, std::end(*response_map));
    auto const* const error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    auto const error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
    auto const error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Invalid Request"sv);
    auto const error_data = error->find_if<tr_variant::Map>(TR_KEY_data);
    ASSERT_NE(error_data, nullptr);
    auto const error_string = error_data->value_if<std::string_view>(TR_KEY_error_string);
    ASSERT_TRUE(error_string);
    EXPECT_EQ(*error_string, "JSON-RPC version is not 2.0"sv);
    auto const id = response_map->value_if<std::nullptr_t>(TR_KEY_id);
    EXPECT_TRUE(id);
}

TEST_F(RpcTest, idSync)
{
    auto ids = std::vector<tr_variant>{};
    ids.emplace_back(12345);
    ids.emplace_back(0.5);
    ids.emplace_back("12345"sv);
    ids.emplace_back(nullptr);

    for (auto const& request_id : ids)
    {
        auto request_map = tr_variant::Map{ 3U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
        request_map[TR_KEY_id].merge(request_id); // copy
        auto request = tr_variant{ std::move(request_map) };

        auto response = tr_variant{};
        tr_rpc_request_exec(
            session_,
            request,
            [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

        auto const* const response_map = response.get_if<tr_variant::Map>();
        ASSERT_NE(response_map, nullptr);
        auto const* const result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
        EXPECT_NE(result, nullptr);
        auto const error = response_map->find(TR_KEY_error);
        EXPECT_EQ(error, std::end(*response_map));
        switch (request_id.index())
        {
        case tr_variant::IntIndex:
            EXPECT_EQ(request_id.value_if<int64_t>(), response_map->value_if<int64_t>(TR_KEY_id));
            break;
        case tr_variant::DoubleIndex:
            EXPECT_EQ(request_id.value_if<double>(), response_map->value_if<double>(TR_KEY_id));
            break;
        case tr_variant::StringIndex:
        case tr_variant::StringViewIndex:
            EXPECT_EQ(request_id.value_if<std::string_view>(), response_map->value_if<std::string_view>(TR_KEY_id));
            break;
        case tr_variant::NullIndex:
            EXPECT_EQ(request_id.value_if<std::nullptr_t>(), response_map->value_if<std::nullptr_t>(TR_KEY_id));
            break;
        default:
            break;
        }
    }
}

TEST_F(RpcTest, idWrongType)
{
    auto ids = std::vector<tr_variant>{};
    ids.emplace_back(tr_variant::Map{});
    ids.emplace_back(tr_variant::Vector{});
    ids.emplace_back(true);

    for (auto const& request_id : ids)
    {
        auto request_map = tr_variant::Map{ 3U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
        request_map[TR_KEY_id].merge(request_id); // copy
        auto request = tr_variant{ std::move(request_map) };

        auto response = tr_variant{};
        tr_rpc_request_exec(
            session_,
            request,
            [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

        auto const* const response_map = response.get_if<tr_variant::Map>();
        ASSERT_NE(response_map, nullptr);
        auto const result = response_map->find(TR_KEY_result);
        EXPECT_EQ(result, std::end(*response_map));
        auto const error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
        ASSERT_NE(error, nullptr);
        auto const error_code = error->value_if<int64_t>(TR_KEY_code);
        ASSERT_TRUE(error_code);
        EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
        auto const error_message = error->value_if<std::string_view>(TR_KEY_message);
        ASSERT_TRUE(error_message);
        EXPECT_EQ(*error_message, "Invalid Request"sv);
        auto const error_data = error->find_if<tr_variant::Map>(TR_KEY_data);
        ASSERT_NE(error_data, nullptr);
        auto const error_string = error_data->value_if<std::string_view>(TR_KEY_error_string);
        ASSERT_TRUE(error_string);
        EXPECT_EQ(*error_string, "id type must be String, Number, or Null"sv);
        auto const id = response_map->value_if<std::nullptr_t>(TR_KEY_id);
        EXPECT_TRUE(id);
    }
}

TEST_F(RpcTest, tagSyncLegacy)
{
    auto request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    request_map.try_emplace(TR_KEY_tag, 12345);
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const result = response_map->value_if<std::string_view>(TR_KEY_result);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, "success"sv);
    auto const tag = response_map->value_if<int64_t>(TR_KEY_tag);
    ASSERT_TRUE(tag);
    EXPECT_EQ(*tag, 12345);
}

TEST_F(RpcTest, idAsync)
{
    auto ids = std::vector<tr_variant>{};
    ids.emplace_back(12345);
    ids.emplace_back(0.5);
    ids.emplace_back("12345"sv);
    ids.emplace_back(nullptr);

    for (auto const& request_id : ids)
    {
        auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
        EXPECT_NE(nullptr, tor);

        auto request_map = tr_variant::Map{ 3U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_rename_path));
        request_map[TR_KEY_id].merge(request_id); // copy

        auto params_map = tr_variant::Map{ 2U };
        params_map.try_emplace(TR_KEY_path, "files-filled-with-zeroes/512");
        params_map.try_emplace(TR_KEY_name, "512_test");
        request_map.try_emplace(TR_KEY_params, std::move(params_map));

        auto request = tr_variant{ std::move(request_map) };
        auto promise = std::promise<tr_variant>{};
        auto future = promise.get_future();
        tr_rpc_request_exec(
            session_,
            request,
            [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
        auto const response = future.get();

        auto const* const response_map = response.get_if<tr_variant::Map>();
        ASSERT_NE(response_map, nullptr);
        auto const result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
        EXPECT_NE(result, nullptr);
        auto const error = response_map->find(TR_KEY_error);
        EXPECT_EQ(error, std::end(*response_map));
        switch (request_id.index())
        {
        case tr_variant::IntIndex:
            EXPECT_EQ(request_id.value_if<int64_t>(), response_map->value_if<int64_t>(TR_KEY_id));
            break;
        case tr_variant::DoubleIndex:
            EXPECT_EQ(request_id.value_if<double>(), response_map->value_if<double>(TR_KEY_id));
            break;
        case tr_variant::StringIndex:
        case tr_variant::StringViewIndex:
            EXPECT_EQ(request_id.value_if<std::string_view>(), response_map->value_if<std::string_view>(TR_KEY_id));
            break;
        case tr_variant::NullIndex:
            EXPECT_EQ(request_id.value_if<std::nullptr_t>(), response_map->value_if<std::nullptr_t>(TR_KEY_id));
            break;
        default:
            break;
        }

        // cleanup; the next iteration renames to the same path, which must be free
        tr_sys_path_remove(tr_pathbuf{ tor->current_dir(), "/files-filled-with-zeroes/512_test"sv });
        tr_torrentRemove(tor, false, nullptr, nullptr);
    }
}

TEST_F(RpcTest, tagAsyncLegacy)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    EXPECT_NE(nullptr, tor);

    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_rename_path));
    request_map.try_emplace(TR_KEY_tag, 12345);

    auto arguments_map = tr_variant::Map{ 2U };
    arguments_map.try_emplace(TR_KEY_path, "files-filled-with-zeroes/512");
    arguments_map.try_emplace(TR_KEY_name, "512_test");
    request_map.try_emplace(TR_KEY_arguments, std::move(arguments_map));

    auto request = tr_variant{ std::move(request_map) };
    auto promise = std::promise<tr_variant>{};
    auto future = promise.get_future();
    tr_rpc_request_exec(
        session_,
        request,
        [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
    auto const response = future.get();

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const result = response_map->value_if<std::string_view>(TR_KEY_result);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, "success"sv);
    auto const tag = response_map->value_if<int64_t>(TR_KEY_tag);
    ASSERT_TRUE(tag);
    EXPECT_EQ(*tag, 12345);

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, NotificationSync)
{
    auto request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    EXPECT_FALSE(response.has_value());
}

TEST_F(RpcTest, NotificationAsync)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    EXPECT_NE(nullptr, tor);

    auto request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_rename_path));

    auto params_map = tr_variant::Map{ 2U };
    params_map.try_emplace(TR_KEY_path, "files-filled-with-zeroes/512");
    params_map.try_emplace(TR_KEY_name, "512_test");
    request_map.try_emplace(TR_KEY_params, std::move(params_map));

    auto request = tr_variant{ std::move(request_map) };
    auto promise = std::promise<tr_variant>{};
    auto future = promise.get_future();
    tr_rpc_request_exec(
        session_,
        request,
        [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
    auto const response = future.get();

    EXPECT_FALSE(response.has_value());

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, tagNoHandler)
{
    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, "sdgdhsgg");
    request_map.try_emplace(TR_KEY_id, 12345);
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const jsonrpc = response_map->value_if<std::string_view>(TR_KEY_jsonrpc);
    ASSERT_TRUE(jsonrpc);
    EXPECT_EQ(*jsonrpc, JsonRpc::Version);
    auto const result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    EXPECT_EQ(result, nullptr);
    auto const error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    auto const error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, JsonRpc::Error::METHOD_NOT_FOUND);
    auto const error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Method not found"sv);
    auto const id = response_map->value_if<int64_t>(TR_KEY_id);
    ASSERT_TRUE(id);
    EXPECT_EQ(*id, 12345);
}

TEST_F(RpcTest, tagNoHandlerLegacy)
{
    auto request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_method, "sdgdhsgg");
    request_map.try_emplace(TR_KEY_tag, 12345);
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto const* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const result = response_map->value_if<std::string_view>(TR_KEY_result);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, "no method name"sv);
    auto const tag = response_map->value_if<int64_t>(TR_KEY_tag);
    ASSERT_TRUE(tag);
    EXPECT_EQ(*tag, 12345);
}

TEST_F(RpcTest, batch)
{
    auto request_vec = tr_variant::Vector{};
    request_vec.reserve(8U);

    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    request_map.try_emplace(TR_KEY_id, 12345);
    request_vec.emplace_back(std::move(request_map));

    request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_set));
    request_vec.emplace_back(std::move(request_map));

    request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    request_map.try_emplace(TR_KEY_id, "12345"sv);
    request_vec.emplace_back(std::move(request_map));

    request_map = tr_variant::Map{ 1U };
    request_map.try_emplace(tr_quark_new("foo"sv), "boo"sv);
    request_vec.emplace_back(std::move(request_map));

    request_vec.emplace_back(1);

    request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, "dnfsojnsdkjf");
    request_map.try_emplace(TR_KEY_id, 12345);
    request_vec.emplace_back(std::move(request_map));

    request_map = tr_variant::Map{ 1U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, "dnfsojnsdkjf");
    request_vec.emplace_back(std::move(request_map));

    request_map = tr_variant::Map{ 2U };
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_stats));
    request_map.try_emplace(TR_KEY_tag, 12345);
    request_vec.emplace_back(std::move(request_map));

    auto request = tr_variant{ std::move(request_vec) };
    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto* const response_vec_ptr = response.get_if<tr_variant::Vector>();
    ASSERT_NE(response_vec_ptr, nullptr);
    auto const& response_vec = *response_vec_ptr;

    ASSERT_EQ(std::size(response_vec), 6U);

    auto const* response_map = response_vec[0].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto const* result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    EXPECT_NE(result, nullptr);
    auto error_it = response_map->find(TR_KEY_error);
    EXPECT_EQ(error_it, std::end(*response_map));
    auto id_int = response_map->value_if<int64_t>(TR_KEY_id);
    ASSERT_TRUE(id_int);
    EXPECT_EQ(*id_int, 12345);

    response_map = response_vec[1].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    EXPECT_NE(result, nullptr);
    error_it = response_map->find(TR_KEY_error);
    EXPECT_EQ(error_it, std::end(*response_map));
    auto id_str = response_map->value_if<std::string_view>(TR_KEY_id);
    ASSERT_TRUE(id_str);
    EXPECT_EQ(*id_str, "12345"sv);

    response_map = response_vec[2].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto result_it = response_map->find(TR_KEY_result);
    EXPECT_EQ(result_it, std::end(*response_map));
    auto error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    auto error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
    auto error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Invalid Request"sv);
    auto id_null = response_map->value_if<std::nullptr_t>(TR_KEY_id);
    EXPECT_TRUE(id_null);

    response_map = response_vec[3].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    result_it = response_map->find(TR_KEY_result);
    EXPECT_EQ(result_it, std::end(*response_map));
    error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
    error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Invalid Request"sv);
    auto error_data = error->find_if<tr_variant::Map>(TR_KEY_data);
    ASSERT_NE(error_data, nullptr);
    auto error_string = error_data->value_if<std::string_view>(TR_KEY_error_string);
    ASSERT_TRUE(error_string);
    EXPECT_EQ(*error_string, "request must be an Object"sv);
    id_null = response_map->value_if<std::nullptr_t>(TR_KEY_id);
    EXPECT_TRUE(id_null);

    response_map = response_vec[4].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    result_it = response_map->find(TR_KEY_result);
    EXPECT_EQ(result_it, std::end(*response_map));
    error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32601); // don't use constants here in case they are wrong
    error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Method not found"sv);
    id_int = response_map->value_if<int64_t>(TR_KEY_id);
    ASSERT_TRUE(id_int);
    EXPECT_EQ(*id_int, 12345);

    response_map = response_vec[5].get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    result_it = response_map->find(TR_KEY_result);
    EXPECT_EQ(result_it, std::end(*response_map));
    error = response_map->find_if<tr_variant::Map>(TR_KEY_error);
    ASSERT_NE(error, nullptr);
    error_code = error->value_if<int64_t>(TR_KEY_code);
    ASSERT_TRUE(error_code);
    EXPECT_EQ(*error_code, -32600); // don't use constants here in case they are wrong
    error_message = error->value_if<std::string_view>(TR_KEY_message);
    ASSERT_TRUE(error_message);
    EXPECT_EQ(*error_message, "Invalid Request"sv);
    error_data = error->find_if<tr_variant::Map>(TR_KEY_data);
    ASSERT_NE(error_data, nullptr);
    error_string = error_data->value_if<std::string_view>(TR_KEY_error_string);
    ASSERT_TRUE(error_string);
    EXPECT_EQ(*error_string, "JSON-RPC version is not 2.0"sv);
    id_null = response_map->value_if<std::nullptr_t>(TR_KEY_id);
    EXPECT_TRUE(id_null);
}

/***
****
***/

TEST_F(RpcTest, sessionGet)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::NoFiles);
    EXPECT_NE(nullptr, tor);

    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_session_get));
    request_map.try_emplace(TR_KEY_id, 12345);
    auto request = tr_variant{ std::move(request_map) };

    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto* response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto* args_map = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    ASSERT_NE(args_map, nullptr);

    // what we expected
    static auto constexpr ExpectedKeysUnsorted = std::array{
        TR_KEY_alt_speed_down,
        TR_KEY_alt_speed_enabled,
        TR_KEY_alt_speed_time_begin,
        TR_KEY_alt_speed_time_day,
        TR_KEY_alt_speed_time_enabled,
        TR_KEY_alt_speed_time_end,
        TR_KEY_alt_speed_up,
        TR_KEY_anti_brute_force_enabled,
        TR_KEY_anti_brute_force_threshold,
        TR_KEY_blocklist_enabled,
        TR_KEY_blocklist_size,
        TR_KEY_blocklist_url,
        TR_KEY_cache_size_mib,
        TR_KEY_config_dir,
        TR_KEY_default_trackers,
        TR_KEY_dht_enabled,
        TR_KEY_download_dir,
        TR_KEY_download_dir_free_space,
        TR_KEY_download_queue_enabled,
        TR_KEY_download_queue_size,
        TR_KEY_encryption,
        TR_KEY_idle_seeding_limit,
        TR_KEY_idle_seeding_limit_enabled,
        TR_KEY_incomplete_dir,
        TR_KEY_incomplete_dir_enabled,
        TR_KEY_lpd_enabled,
        TR_KEY_peer_limit_global,
        TR_KEY_peer_limit_per_torrent,
        TR_KEY_peer_port,
        TR_KEY_peer_port_random_on_start,
        TR_KEY_pex_enabled,
        TR_KEY_port_forwarding_enabled,
        TR_KEY_preferred_transports,
        TR_KEY_proxy_rules,
        TR_KEY_proxy_url,
        TR_KEY_queue_stalled_enabled,
        TR_KEY_queue_stalled_minutes,
        TR_KEY_rename_partial_files,
        TR_KEY_reqq,
        TR_KEY_rpc_version,
        TR_KEY_rpc_version_minimum,
        TR_KEY_rpc_version_semver,
        TR_KEY_script_torrent_added_enabled,
        TR_KEY_script_torrent_added_filename,
        TR_KEY_script_torrent_done_enabled,
        TR_KEY_script_torrent_done_filename,
        TR_KEY_script_torrent_done_seeding_enabled,
        TR_KEY_script_torrent_done_seeding_filename,
        TR_KEY_seed_queue_enabled,
        TR_KEY_seed_queue_size,
        TR_KEY_seed_ratio_limit,
        TR_KEY_seed_ratio_limited,
        TR_KEY_sequential_download,
        TR_KEY_session_id,
        TR_KEY_speed_limit_down,
        TR_KEY_speed_limit_down_enabled,
        TR_KEY_speed_limit_up,
        TR_KEY_speed_limit_up_enabled,
        TR_KEY_start_added_torrents,
        TR_KEY_tcp_enabled,
        TR_KEY_trash_original_torrent_files,
        TR_KEY_units,
        TR_KEY_utp_enabled,
        TR_KEY_version,
    };

    auto const expected_keys = std::set<tr_quark>{ std::begin(ExpectedKeysUnsorted), std::end(ExpectedKeysUnsorted) };

    // what we got
    std::set<tr_quark> actual_keys;
    for (auto const& [key, val] : *args_map)
    {
        actual_keys.insert(key);
    }

    auto missing_keys = std::vector<tr_quark>{};
    std::set_difference(
        std::begin(expected_keys),
        std::end(expected_keys),
        std::begin(actual_keys),
        std::end(actual_keys),
        std::inserter(missing_keys, std::begin(missing_keys)));
    EXPECT_EQ(decltype(missing_keys){}, missing_keys);

    auto unexpected_keys = std::vector<tr_quark>{};
    std::set_difference(
        std::begin(actual_keys),
        std::end(actual_keys),
        std::begin(expected_keys),
        std::end(expected_keys),
        std::inserter(unexpected_keys, std::begin(unexpected_keys)));
    EXPECT_EQ(decltype(unexpected_keys){}, unexpected_keys);

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, sessionSetProxySettings)
{
    auto const exec = [this](tr_quark method, tr_variant::Map params)
    {
        auto request_map = tr_variant::Map{ 4U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(method));
        request_map.try_emplace(TR_KEY_params, std::move(params));
        request_map.try_emplace(TR_KEY_id, 12345);

        auto request = tr_variant{ std::move(request_map) };
        auto response = tr_variant{};
        tr_rpc_request_exec(
            session_,
            request,
            [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });
        return response;
    };

    static auto constexpr Rules = "*.onion/* socks5h://127.0.0.1:9050\n"sv;

    auto params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_proxy_url, "socks5://127.0.0.1:1080"sv);
    params.try_emplace(TR_KEY_proxy_rules, Rules);
    exec(TR_KEY_session_set, std::move(params));
    EXPECT_EQ("socks5://127.0.0.1:1080"sv, session_->settings().proxy_url.value_or(""));
    EXPECT_EQ(Rules, session_->settings().proxy_rules.text());

    auto response = exec(TR_KEY_session_get, {});
    auto const* result = response.get_if<tr_variant::Map>()->find_if<tr_variant::Map>(TR_KEY_result);
    ASSERT_NE(nullptr, result);
    EXPECT_EQ("socks5://127.0.0.1:1080"sv, result->value_if<std::string_view>(TR_KEY_proxy_url).value_or(""sv));
    EXPECT_EQ(Rules, result->value_if<std::string_view>(TR_KEY_proxy_rules).value_or(""sv));

    params = tr_variant::Map{ 1U };
    params.try_emplace(TR_KEY_proxy_url, nullptr);
    exec(TR_KEY_session_set, std::move(params));
    EXPECT_FALSE(session_->settings().proxy_url);

    response = exec(TR_KEY_session_get, {});
    result = response.get_if<tr_variant::Map>()->find_if<tr_variant::Map>(TR_KEY_result);
    ASSERT_NE(nullptr, result);
    EXPECT_TRUE(result->value_if<std::nullptr_t>(TR_KEY_proxy_url));
}

TEST_F(RpcTest, torrentGet)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::NoFiles);
    EXPECT_NE(nullptr, tor);

    auto request_map = tr_variant::Map{ 3U };

    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_get));
    request_map.try_emplace(TR_KEY_id, 12345);

    auto params = tr_variant::Map{ 1U };
    auto fields = tr_variant::Vector{};
    fields.emplace_back(tr_quark_get_string_view(TR_KEY_id));
    params.try_emplace(TR_KEY_fields, std::move(fields));
    request_map.try_emplace(TR_KEY_params, std::move(params));

    auto request = tr_variant{ std::move(request_map) };
    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto* response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto* result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    ASSERT_NE(result, nullptr);

    auto* torrents = result->find_if<tr_variant::Vector>(TR_KEY_torrents);
    ASSERT_NE(torrents, nullptr);
    EXPECT_EQ(1UL, std::size(*torrents));

    auto* first_torrent = (*torrents)[0].get_if<tr_variant::Map>();
    ASSERT_NE(first_torrent, nullptr);
    auto first_torrent_id = first_torrent->value_if<int64_t>(TR_KEY_id);
    ASSERT_TRUE(first_torrent_id);
    EXPECT_EQ(1, *first_torrent_id);

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

// the response may outlive the torrent it describes
TEST_F(RpcTest, torrentGetHashStringOutlivesItsTorrent)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::NoFiles);
    ASSERT_NE(nullptr, tor);
    auto const expected = std::string{ tor->info_hash_string().sv() };

    auto request_map = tr_variant::Map{ 3U };
    request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
    request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_get));
    request_map.try_emplace(TR_KEY_id, 12345);

    auto params = tr_variant::Map{ 1U };
    auto fields = tr_variant::Vector{};
    fields.emplace_back(tr_quark_get_string_view(TR_KEY_hash_string));
    params.try_emplace(TR_KEY_fields, std::move(fields));
    request_map.try_emplace(TR_KEY_params, std::move(params));

    auto request = tr_variant{ std::move(request_map) };
    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    // on the session thread, removal frees the torrent before returning
    auto removed = std::promise<void>{};
    session_->run_in_session_thread(
        [tor, &removed]()
        {
            tr_torrentRemove(tor, false, nullptr, nullptr);
            removed.set_value();
        });
    removed.get_future().wait();

    auto* const response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto* const result = response_map->find_if<tr_variant::Map>(TR_KEY_result);
    ASSERT_NE(result, nullptr);
    auto* const torrents = result->find_if<tr_variant::Vector>(TR_KEY_torrents);
    ASSERT_NE(torrents, nullptr);
    ASSERT_EQ(1U, std::size(*torrents));
    auto* const first_torrent = (*torrents)[0].get_if<tr_variant::Map>();
    ASSERT_NE(first_torrent, nullptr);
    EXPECT_EQ(first_torrent->value_if<std::string_view>(TR_KEY_hash_string), expected);
}

TEST_F(RpcTest, torrentGetLegacy)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::NoFiles);
    EXPECT_NE(nullptr, tor);

    auto request_map = tr_variant::Map{ 1U };

    request_map.try_emplace(TR_KEY_method, tr_quark_get_string_view(TR_KEY_torrent_get_kebab));

    auto args_in = tr_variant::Map{ 1U };
    auto fields = tr_variant::Vector{};
    fields.emplace_back(tr_quark_get_string_view(TR_KEY_id));
    args_in.try_emplace(TR_KEY_fields, std::move(fields));
    request_map.try_emplace(TR_KEY_arguments, std::move(args_in));

    auto request = tr_variant{ std::move(request_map) };
    auto response = tr_variant{};
    tr_rpc_request_exec(
        session_,
        request,
        [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });

    auto* response_map = response.get_if<tr_variant::Map>();
    ASSERT_NE(response_map, nullptr);
    auto* args_out = response_map->find_if<tr_variant::Map>(TR_KEY_arguments);
    ASSERT_NE(args_out, nullptr);

    auto* torrents = args_out->find_if<tr_variant::Vector>(TR_KEY_torrents);
    ASSERT_NE(torrents, nullptr);
    EXPECT_EQ(1UL, std::size(*torrents));

    auto* first_torrent = (*torrents)[0].get_if<tr_variant::Map>();
    ASSERT_NE(first_torrent, nullptr);
    auto first_torrent_id = first_torrent->value_if<int64_t>(TR_KEY_id);
    ASSERT_TRUE(first_torrent_id);
    EXPECT_EQ(1, *first_torrent_id);

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, torrentMerge)
{
    auto* const src = zeroTorrentInit(ZeroTorrentState::NoFiles);
    ASSERT_NE(nullptr, src);
    auto* const dst = torrentInitFromFile("ubuntu-20.04.4-desktop-amd64.iso.torrent");
    ASSERT_NE(nullptr, dst);
    auto const src_id = src->id();
    auto const dst_id = dst->id();

    src->bytes_corrupt_ += 1U;
    src->bytes_downloaded_ += 20U;
    src->bytes_uploaded_ += 300U;
    dst->bytes_corrupt_ += 4000U;
    dst->bytes_downloaded_ += 50000U;
    dst->bytes_uploaded_ += 600000U;

    auto const exec = [this](tr_variant::Map params)
    {
        auto request_map = tr_variant::Map{ 4U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_merge));
        request_map.try_emplace(TR_KEY_id, 12345);
        request_map.try_emplace(TR_KEY_params, std::move(params));

        auto request = tr_variant{ std::move(request_map) };
        auto response = tr_variant{};
        tr_rpc_request_exec(
            session_,
            request,
            [&response](tr_session* /*session*/, tr_variant&& resp) { response = std::move(resp); });
        auto const* const response_map = response.get_if<tr_variant::Map>();
        EXPECT_NE(nullptr, response_map);
        return response_map != nullptr && response_map->find_if<tr_variant::Map>(TR_KEY_result) != nullptr;
    };

    auto const make_ids = [](std::initializer_list<tr_torrent_id_t> ids)
    {
        auto vec = tr_variant::Vector{};
        for (auto const id : ids)
        {
            vec.emplace_back(id);
        }
        return vec;
    };

    auto const expect_counters = [dst](uint64_t corrupt, uint64_t downloaded, uint64_t uploaded)
    {
        auto const* const st = tr_torrentStat(dst);
        EXPECT_EQ(corrupt, st->corruptEver);
        EXPECT_EQ(downloaded, st->downloadedEver);
        EXPECT_EQ(uploaded, st->uploadedEver);
    };

    // no sources
    auto params = tr_variant::Map{ 1U };
    params.try_emplace(TR_KEY_target, dst_id);
    EXPECT_FALSE(exec(std::move(params)));
    expect_counters(4000U, 50000U, 600000U);

    // target is a source
    params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_ids, make_ids({ src_id, dst_id }));
    params.try_emplace(TR_KEY_target, dst_id);
    EXPECT_FALSE(exec(std::move(params)));
    expect_counters(4000U, 50000U, 600000U);

    // unknown target
    params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_ids, src_id);
    params.try_emplace(TR_KEY_target, dst_id + src_id);
    EXPECT_FALSE(exec(std::move(params)));
    expect_counters(4000U, 50000U, 600000U);

    // merge, keeping the source; duplicate ids are merged once
    auto const src_seeding = tr_torrentStat(src)->secondsSeeding;
    auto const dst_seeding = tr_torrentStat(dst)->secondsSeeding;
    params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_ids, make_ids({ src_id, src_id }));
    params.try_emplace(TR_KEY_target, dst_id);
    EXPECT_TRUE(exec(std::move(params)));
    expect_counters(4001U, 50020U, 600300U);
    EXPECT_EQ(src_seeding + dst_seeding, tr_torrentStat(dst)->secondsSeeding);
    EXPECT_EQ(src, session_->torrents().get(src_id));

    // merge by hash, removing the source
    params = tr_variant::Map{ 3U };
    params.try_emplace(TR_KEY_ids, src_id);
    params.try_emplace(TR_KEY_target, dst->info_hash_string().sv());
    params.try_emplace(TR_KEY_remove_sources, true);
    EXPECT_TRUE(exec(std::move(params)));
    expect_counters(4002U, 50040U, 600600U);
    EXPECT_TRUE(waitFor([this, src_id]() { return session_->torrents().get(src_id) == nullptr; }, 5s));

    // cleanup
    tr_torrentRemove(dst, false, nullptr, nullptr);
}

TEST_F(RpcTest, torrentRenameFiles)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    auto const tor_id = tor->id();
    auto const download_dir = std::string{ tor->download_dir().sv() };

    auto const exec = [this, tor_id](tr_variant::Vector paths, std::optional<std::string_view> location = {})
    {
        auto params = tr_variant::Map{ 3U };
        params.try_emplace(TR_KEY_ids, tor_id);
        params.try_emplace(TR_KEY_file_paths, std::move(paths));
        if (location)
        {
            params.try_emplace(TR_KEY_location, *location);
        }

        auto request_map = tr_variant::Map{ 4U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_rename_files));
        request_map.try_emplace(TR_KEY_id, 12345);
        request_map.try_emplace(TR_KEY_params, std::move(params));

        auto request = tr_variant{ std::move(request_map) };
        auto promise = std::promise<tr_variant>{};
        auto future = promise.get_future();
        tr_rpc_request_exec(
            session_,
            request,
            [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
        auto response = future.get();

        auto* const response_map = response.get_if<tr_variant::Map>();
        EXPECT_NE(nullptr, response_map);
        auto* const result = response_map != nullptr ? response_map->find_if<tr_variant::Map>(TR_KEY_result) : nullptr;
        return result != nullptr ? std::optional<tr_variant::Map>{ std::move(*result) } : std::nullopt;
    };

    auto const make_paths = [](std::initializer_list<std::optional<std::string_view>> paths)
    {
        auto vec = tr_variant::Vector{};
        for (auto const& path : paths)
        {
            if (path)
            {
                vec.emplace_back(*path);
            }
            else
            {
                vec.emplace_back(nullptr);
            }
        }
        return vec;
    };

    auto const expect_files = [tor](std::string_view location, std::array<std::string_view, 3U> const& subpaths)
    {
        EXPECT_EQ(location, tor->download_dir().sv());
        for (tr_file_index_t i = 0; i < std::size(subpaths); ++i)
        {
            EXPECT_EQ(subpaths[i], tor->file_subpath(i));
            auto const found = tor->find_file(i);
            EXPECT_TRUE(found);
            EXPECT_EQ(tr_pathbuf(location, '/', subpaths[i]), found ? found->filename().sv() : ""sv);
        }
    };

    static auto constexpr OriginalSubpaths = std::array<std::string_view, 3U>{
        "files-filled-with-zeroes/1048576"sv,
        "files-filled-with-zeroes/4096"sv,
        "files-filled-with-zeroes/512"sv,
    };

    // bad requests change nothing
    EXPECT_FALSE(exec(make_paths({ std::nullopt, std::nullopt })));
    EXPECT_FALSE(exec(make_paths({ std::nullopt, std::nullopt, "files-filled-with-zeroes/4096" })));
    EXPECT_FALSE(exec(make_paths({ std::nullopt, std::nullopt, "../512" })));
    EXPECT_FALSE(exec(make_paths({ std::nullopt, std::nullopt, std::nullopt }), "relative/path"sv));
    auto paths = make_paths({ std::nullopt, std::nullopt });
    paths.emplace_back(512);
    EXPECT_FALSE(exec(std::move(paths)));
    expect_files(download_dir, OriginalSubpaths);

    // move the top-level folder into the location
    auto const zeroes_dir = std::string{ tr_pathbuf{ download_dir, "/files-filled-with-zeroes"sv } };
    auto result = exec(make_paths({ "1048576", "4096", "512" }), zeroes_dir);
    ASSERT_TRUE(result);
    EXPECT_EQ(tor_id, result->value_if<int64_t>(TR_KEY_id));
    EXPECT_EQ("files-filled-with-zeroes"sv, result->value_if<std::string_view>(TR_KEY_name));
    expect_files(zeroes_dir, { "1048576", "4096", "512" });

    // move files across directories, and back into a common top-level folder
    result = exec(make_paths({ std::nullopt, "a/b/4096", "c/512" }));
    ASSERT_TRUE(result);
    expect_files(zeroes_dir, { "1048576", "a/b/4096", "c/512" });
    result = exec(make_paths({ "zeroes/1048576", "zeroes/4096", "zeroes/512" }), download_dir);
    ASSERT_TRUE(result);
    EXPECT_EQ("zeroes"sv, result->value_if<std::string_view>(TR_KEY_name));
    expect_files(download_dir, { "zeroes/1048576", "zeroes/4096", "zeroes/512" });

    blockingTorrentVerify(tor);
    EXPECT_EQ(0, tr_torrentStat(tor)->leftUntilDone);

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, torrentRenamePathNewPath)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    auto const tor_id = tor->id();
    auto const download_dir = std::string{ tor->download_dir().sv() };

    auto const exec = [this, tor_id](tr_variant::Map params)
    {
        params.try_emplace(TR_KEY_ids, tor_id);

        auto request_map = tr_variant::Map{ 4U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_rename_path));
        request_map.try_emplace(TR_KEY_id, 12345);
        request_map.try_emplace(TR_KEY_params, std::move(params));

        auto request = tr_variant{ std::move(request_map) };
        auto promise = std::promise<tr_variant>{};
        auto future = promise.get_future();
        tr_rpc_request_exec(
            session_,
            request,
            [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
        auto response = future.get();

        auto* const response_map = response.get_if<tr_variant::Map>();
        EXPECT_NE(nullptr, response_map);
        auto* const result = response_map != nullptr ? response_map->find_if<tr_variant::Map>(TR_KEY_result) : nullptr;
        return result != nullptr ? std::optional<tr_variant::Map>{ std::move(*result) } : std::nullopt;
    };

    // move a file out of its folder
    auto params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_path, "files-filled-with-zeroes/512"sv);
    params.try_emplace(TR_KEY_new_path, "zeroes/512"sv);
    auto result = exec(std::move(params));
    ASSERT_TRUE(result);
    EXPECT_EQ(tor_id, result->value_if<int64_t>(TR_KEY_id));
    EXPECT_EQ("files-filled-with-zeroes/512"sv, result->value_if<std::string_view>(TR_KEY_path));
    EXPECT_EQ("512"sv, result->value_if<std::string_view>(TR_KEY_name));
    EXPECT_EQ("zeroes/512"sv, result->value_if<std::string_view>(TR_KEY_new_path));
    EXPECT_EQ("zeroes/512"sv, tor->file_subpath(2));
    EXPECT_EQ(tr_pathbuf(download_dir, "/zeroes/512"sv), tr_torrentFindFile(tor, 2));

    // a path that is taken by another file
    params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_path, "zeroes/512"sv);
    params.try_emplace(TR_KEY_new_path, "files-filled-with-zeroes/4096"sv);
    EXPECT_FALSE(exec(std::move(params)));
    EXPECT_EQ("zeroes/512"sv, tor->file_subpath(2));

    // `name` and `new_path` are mutually exclusive
    params = tr_variant::Map{ 3U };
    params.try_emplace(TR_KEY_path, "zeroes/512"sv);
    params.try_emplace(TR_KEY_name, "1024"sv);
    params.try_emplace(TR_KEY_new_path, "1024"sv);
    EXPECT_FALSE(exec(std::move(params)));
    EXPECT_EQ("zeroes/512"sv, tor->file_subpath(2));

    // `name` keeps working as before, and its response has `new_path` too
    params = tr_variant::Map{ 2U };
    params.try_emplace(TR_KEY_path, "zeroes/512"sv);
    params.try_emplace(TR_KEY_name, "1024"sv);
    result = exec(std::move(params));
    ASSERT_TRUE(result);
    EXPECT_EQ("1024"sv, result->value_if<std::string_view>(TR_KEY_name));
    EXPECT_EQ("zeroes/1024"sv, result->value_if<std::string_view>(TR_KEY_new_path));
    EXPECT_EQ("zeroes/1024"sv, tor->file_subpath(2));

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

TEST_F(RpcTest, torrentAddFilePaths)
{
    auto const exec = [this](std::string_view filename, tr_variant::Vector paths)
    {
        auto params = tr_variant::Map{ 3U };
        params.try_emplace(TR_KEY_filename, filename);
        params.try_emplace(TR_KEY_paused, true);
        params.try_emplace(TR_KEY_file_paths, std::move(paths));

        auto request_map = tr_variant::Map{ 4U };
        request_map.try_emplace(TR_KEY_jsonrpc, JsonRpc::Version);
        request_map.try_emplace(TR_KEY_method, tr_variant::unmanaged_string(TR_KEY_torrent_add));
        request_map.try_emplace(TR_KEY_id, 12345);
        request_map.try_emplace(TR_KEY_params, std::move(params));

        auto request = tr_variant{ std::move(request_map) };
        auto promise = std::promise<tr_variant>{};
        auto future = promise.get_future();
        tr_rpc_request_exec(
            session_,
            request,
            [&promise](tr_session* /*session*/, tr_variant&& resp) { promise.set_value(std::move(resp)); });
        auto response = future.get();

        auto* const response_map = response.get_if<tr_variant::Map>();
        EXPECT_NE(nullptr, response_map);
        auto* const result = response_map != nullptr ? response_map->find_if<tr_variant::Map>(TR_KEY_result) : nullptr;
        return result != nullptr ? std::optional<tr_variant::Map>{ std::move(*result) } : std::nullopt;
    };

    auto const make_paths = [](std::initializer_list<tr_variant> paths)
    {
        auto vec = tr_variant::Vector{};
        for (auto const& path : paths)
        {
            vec.emplace_back().merge(path);
        }
        return vec;
    };

    // "android x86 8.1 r6 ISO/android-x86-8.1-r6.iso"
    auto const filename = tr_pathbuf{ LIBTRANSMISSION_TEST_ASSETS_DIR, "/Android-x86 8.1 r6 iso.torrent"sv };

    // bad requests add nothing
    EXPECT_FALSE(exec(filename, make_paths({ "a", "b" })));
    EXPECT_FALSE(exec(filename, make_paths({ "../a" })));
    EXPECT_FALSE(exec(filename, make_paths({ 1 })));
    EXPECT_FALSE(exec("magnet:?xt=urn:btih:fa5794674a18241bec985ddc3390e3cb171345e4"sv, make_paths({ "a" })));
    EXPECT_EQ(0U, std::size(session_->torrents()));

    // the torrent is created with the given paths
    auto const result = exec(filename, make_paths({ "android-x86-8.1-r6.iso" }));
    ASSERT_TRUE(result);
    auto const* const added = result->find_if<tr_variant::Map>(TR_KEY_torrent_added);
    ASSERT_NE(nullptr, added);
    EXPECT_EQ("android-x86-8.1-r6.iso"sv, added->value_if<std::string_view>(TR_KEY_name));
    auto* const tor = session_->torrents().get(static_cast<tr_torrent_id_t>(added->value_if<int64_t>(TR_KEY_id).value_or(0)));
    ASSERT_NE(nullptr, tor);
    EXPECT_EQ("android-x86-8.1-r6.iso"sv, tor->file_subpath(0));

    // cleanup
    tr_torrentRemove(tor, false, nullptr, nullptr);
}

namespace free_space_test
{
constexpr std::string_view BadRequest = R"json({
    "id": 39693,
    "jsonrpc": "2.0",
    "method": "free_space",
    "params": {
        "path": "this/path/is/not/absolute"
    }
})json";
constexpr std::string_view BadResponse = R"json({
    "error": {
        "code": 3,
        "data": {
            "error_string": "directory path is not absolute"
        },
        "message": "path is not absolute"
    },
    "id": 39693,
    "jsonrpc": "2.0"
})json";

TEST_F(RpcTest, relativeFreeSpaceError)
{
    auto constexpr Input = BadRequest;
    auto constexpr Expected = BadResponse;
    auto const actual = makeRequest(session_, Input);
    EXPECT_EQ(Expected, actual);
}

constexpr std::string_view BadRequestLegacy = R"json({
    "arguments": {
        "path": "this/path/is/not/absolute"
    },
    "method": "free-space",
    "tag": 39693
})json";

constexpr std::string_view BadResponseLegacy = R"json({
    "arguments": {},
    "result": "directory path is not absolute",
    "tag": 39693
})json";

TEST_F(RpcTest, relativeFreeSpaceErrorLegacy)
{
    auto constexpr Input = BadRequestLegacy;
    auto constexpr Expected = BadResponseLegacy;
    auto const actual = makeRequest(session_, Input);
    EXPECT_EQ(Expected, actual);
}

#ifdef _WIN32
// JSON expects backslashes escaped, hence the double escaping here.
#define RPC_NON_EXISTENT_PATH "C:\\\\this\\\\path\\\\does\\\\not\\\\exist"
#else
#define RPC_NON_EXISTENT_PATH "/this/path/does/not/exist"
#endif

constexpr std::string_view WellFormedRequest = R"json({
    "id": 41414,
    "jsonrpc": "2.0",
    "method": "free_space",
    "params": {
        "path": ")json" RPC_NON_EXISTENT_PATH R"json("
    }
})json";

constexpr std::string_view WellFormedResponse = R"json({
    "id": 41414,
    "jsonrpc": "2.0",
    "result": {
        "path": ")json" RPC_NON_EXISTENT_PATH R"json(",
        "size_bytes": -1,
        "total_size": -1
    }
})json";

TEST_F(RpcTest, DISABLED_wellFormedFreeSpace)
{
    auto constexpr Input = WellFormedRequest;
    auto constexpr Expected = WellFormedResponse;
    auto const actual = makeRequest(session_, Input);
    EXPECT_EQ(Expected, actual);
}

constexpr std::string_view WellFormedLegacyRequest = R"json({
    "arguments": {
        "path": ")json" RPC_NON_EXISTENT_PATH R"json("
    },
    "method": "free-space",
    "tag": 41414
})json";

constexpr std::string_view WellFormedLegacyResponse = R"json({
    "arguments": {
        "path": ")json" RPC_NON_EXISTENT_PATH R"json(",
        "size-bytes": -1,
        "total_size": -1
    },
    "result": "success",
    "tag": 41414
})json";

#undef RPC_NON_EXISTENT_PATH

TEST_F(RpcTest, DISABLED_wellFormedLegacyFreeSpace)
{
    auto constexpr Input = WellFormedLegacyRequest;
    auto constexpr Expected = WellFormedLegacyResponse;
    auto const actual = makeRequest(session_, Input);
    EXPECT_EQ(Expected, actual);
}
} // namespace free_space_test

} // namespace libtransmission::test
