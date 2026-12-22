//leaks --atExit --list -- ./build-test/logger_tests --gtest_shuffle --gtest_repeat=3 --gtest_filter="FileOpsTests.*"
//leaks --atExit --list -- ./build-test/logger_tests --gtest_shuffle --gtest_repeat=3 --gtest_filter=FileOpsTests.testWriteFileWith_1_Byte_Hex_DataStream

/*
 * FileOpsTest.cpp
 * Unit tests for FileOps functions using Google Test framework.
 *
 * MIT License
 *
 * Copyright (c) 2024
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 * This file contains unit tests for the FileOps class, covering file creation,
 * deletion, renaming, reading, writing, appending, and binary data operations.
 * The tests use the Google Test framework.
 */

#include "FileOps.hpp"
#include "CommonFunc.hpp"
#include "../src/ArchiveDir.hpp"   // internal helper under test
#ifndef _WIN32
#include <sys/stat.h>
#include <fcntl.h>
#endif

#include <bitset>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <thread>
#include <set>

using namespace logger;

class FileOpsTests : public CommonTestDataGenerator
{
    public:
        /**
         * @brief Test Binary Data and Stream
         * * This function tests writing binary data to the console or a data stream.
         * * It uses the ConsoleOpsTestClass to write the binary data and then validates the written data.
         *
         * @param bits The number of bits for the binary data (8, 16, 32, or 64)
         * @param isDataStream Whether to write the data as a stream or not
         * @param bindata The binary data to be written as a vector
         */
        template<typename DataType>
        static void testBinaryDataAndStream(const int bits, 
                                            const bool isDataStream,
                                            const std::vector<DataType>& bindata)
        {
            std::uintmax_t maxFileSize = 1024 * 1000;
            auto fileName = generateRandomFileName();
            FileOps file(maxFileSize, fileName);
            if (isDataStream)
            {
                file.write(bindata);
            }
            else
            {
                for (const auto& data : bindata)
                    file.write(data);
            }
            ASSERT_TRUE(file.fileExists());
            file.readFile();
            auto fileContents = file.getFileContent();
            ASSERT_FALSE(fileContents.empty());
            ASSERT_EQ(bindata.size(), fileContents.size());
            for (const auto& data : bindata)
            {
                auto fileData = fileContents.front();
                fileContents.pop();
                DataType fileDataBin;
                switch (bits)
                {
                    case 8:
                        fileDataBin = static_cast<DataType>(std::bitset<8>(fileData).to_ulong());
                        break;
                    case 16:
                        fileDataBin = static_cast<DataType>(std::bitset<16>(fileData).to_ulong());
                        break;
                    case 32:
                        fileDataBin = static_cast<DataType>(std::bitset<32>(fileData).to_ulong());
                        break;
                    case 64:
                        fileDataBin = static_cast<DataType>(std::bitset<64>(fileData).to_ullong());
                        break;
                    default:
                        ASSERT_TRUE(false);
                        break;
                }
                EXPECT_EQ(data, fileDataBin);
            }
            ASSERT_TRUE(file.deleteFile());
        }
};

TEST_F(FileOpsTests, testDefault)
{
    std::uintmax_t maxFileSize = 1024 * 1024;
    FileOps fileOps(maxFileSize);

    ASSERT_EQ(fileOps.getFileName(), nullString);
    ASSERT_EQ(fileOps.getFilePath(), nullString);
    ASSERT_EQ(fileOps.getFileExtension(), nullString);
    ASSERT_EQ(fileOps.getFilePathObj().string(), nullString);
    ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
    ASSERT_TRUE(fileOps.getFileContent().empty());
}

TEST_F(FileOpsTests, testParamConstructor)
{
    std::uintmax_t maxFileSize = 1024;
    // Test with file name only
    std::string fileName = "TestFile";
    std::string expFileExtn = ".txt";
    fileName += expFileExtn;
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    std::filesystem::path expFilePathObj(expFilePath + fileName);
    {
        FileOps fileOps(maxFileSize, fileName);
        ASSERT_EQ(fileOps.getFileName(), fileName);
        ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    // Test with file name (with extension)
    fileName = "TestFileSecond.log";
    expFileExtn = fileName.substr(fileName.find_last_of('.'));
    expFilePathObj = std::filesystem::path(expFilePath + fileName);
    {
        FileOps fileOps(maxFileSize, fileName);
        ASSERT_EQ(fileOps.getFileName(), fileName);
        ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    // Test with file name (with extension) and path 1
    expFilePath = getPathSeperator() + "tmp" + getPathSeperator() + "test";
    expFilePath += getPathSeperator();
    fileName = "TestFileThird.log";
    expFileExtn = fileName.substr(fileName.find_last_of('.'));
    expFilePathObj = std::filesystem::path(expFilePath + fileName);
    {
        FileOps fileOps(maxFileSize, fileName, expFilePath);
        ASSERT_EQ(fileOps.getFileName(), fileName);
        ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    // Test with file name (with extension) and path 2
    expFilePath = getPathSeperator() + "tmp" + getPathSeperator() + "test" + getPathSeperator();
    fileName = "TestFileFourth.log";
    expFileExtn = fileName.substr(fileName.find_last_of('.'));
    expFilePathObj = std::filesystem::path(expFilePath + fileName);
    {
        FileOps fileOps(maxFileSize, fileName, expFilePath);
        ASSERT_EQ(fileOps.getFileName(), fileName);
        ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    fileName = "TestFileFifth";
    expFileExtn = ".log";
    {
        FileOps fileOps(maxFileSize, fileName, expFilePath, expFileExtn);

        expFilePathObj = std::filesystem::path(expFilePath + fileName + expFileExtn);
        fileName += expFileExtn;

        ASSERT_EQ(fileOps.getFileName(), fileName);
        ASSERT_EQ(fileOps.getMaxFileSize(), maxFileSize);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
}

TEST_F(FileOpsTests, testSetFileName)
{
    std::uintmax_t maxFileSize = 1024;
    std::string fileName = "TestFile";
    std::string expFileExtn = ".txt";
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    {
        FileOps fileOps(maxFileSize);
        fileOps.setFileName(fileName);
        fileName += expFileExtn;
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    fileName = "TestFileSecond.log";
    expFileExtn = fileName.substr(fileName.find_last_of('.'));
    {
        FileOps fileOps(maxFileSize);
        fileOps.setFileName(fileName);
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    fileName = getPathSeperator() + "tmp" + getPathSeperator() + "test" + getPathSeperator() + "TestFileSecond.log";
    expFileExtn = fileName.substr(fileName.find_last_of('.'));
    expFilePath = fileName.substr(0, fileName.find_last_of(getPathSeperator()) + 1);
    {
        FileOps fileOps(maxFileSize);
        fileOps.setFileName(fileName);
        std::filesystem::path expFilePathObj(fileName);
        auto expFileName = fileName.substr(fileName.find_last_of(getPathSeperator()) + 1);

        ASSERT_EQ(fileOps.getFileName(), expFileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
}

TEST_F(FileOpsTests, testSetFilePath)
{
    std::uintmax_t maxFileSize = 1024;
    std::string fileName = "TestFile.txt";
    auto expFileExtn = fileName.substr(fileName.find_last_of('.'));
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    {
        FileOps fileOps(maxFileSize, fileName);
        fileOps.setFilePath(expFilePath);
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    {
        auto expFilePath = getPathSeperator() + "tmp" + getPathSeperator() + "test";
        FileOps fileOps(maxFileSize, fileName);
        fileOps.setFilePath(expFilePath);
        std::filesystem::path expFilePathObj(expFilePath + getPathSeperator() + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), std::string(expFilePath + getPathSeperator()));
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
    {
        FileOps fileOps(maxFileSize, fileName);
        auto expFilePath = getPathSeperator() + "tmp" + getPathSeperator() + "test" + getPathSeperator();
        fileOps.setFilePath(expFilePath);
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());
    }
}

TEST_F(FileOpsTests, testSetFileExtension)
{
    std::uintmax_t maxFileSize = 1024;
    std::string fileName = "TestFile";
    std::string expFileExtn = ".txt";
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    {
        FileOps fileOps(maxFileSize);
        fileOps.setFileExtension(expFileExtn).setFileName(fileName);
        fileName += expFileExtn;
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), expFileExtn);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());

        fileOps.setFileExtension(".log");
        fileName = "TestFile.log";
        expFilePathObj = std::filesystem::path(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFileExtension(), ".log");
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
    }
}

TEST_F(FileOpsTests, testCreateAndDeleteFile)
{
    std::uintmax_t maxFileSize = 1024;
    std::string fileName = "TestFile.txt";
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    {
        FileOps fileOps(maxFileSize, fileName);
        fileOps.createFile();
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());

        ASSERT_TRUE(fileOps.fileExists());
        ASSERT_TRUE(fileOps.deleteFile());
        ASSERT_FALSE(fileOps.fileExists());
        ASSERT_FALSE(fileOps.deleteFile());
    }
    {
        FileOps fileOps(maxFileSize);
        std::filesystem::path expFilePathObj(expFilePath + fileName);
        FileOps::createFile(expFilePathObj);
        ASSERT_TRUE(FileOps::fileExists(expFilePathObj));
        ASSERT_TRUE(FileOps::removeFile(expFilePathObj));
        ASSERT_FALSE(FileOps::fileExists(expFilePathObj));
    }
}

TEST_F(FileOpsTests, testRenameFile)
{
    std::uintmax_t maxFileSize = 1024;
    std::string fileName = "TestFile.txt";
    auto expFilePath = std::filesystem::current_path().string() + getPathSeperator();
    {
        FileOps fileOps(maxFileSize, fileName);
        fileOps.createFile();
        std::filesystem::path expFilePathObj(expFilePath + fileName);

        ASSERT_EQ(fileOps.getFileName(), fileName);
        EXPECT_EQ(fileOps.getFilePath(), expFilePath);
        EXPECT_EQ(fileOps.getFilePathObj().string(), expFilePathObj.string());
        ASSERT_TRUE(fileOps.getFileContent().empty());

        auto newFileName = "TestFileRenamed.txt";
        ASSERT_TRUE(fileOps.renameFile(newFileName));
        ASSERT_FALSE(FileOps::fileExists(expFilePathObj));
        EXPECT_TRUE(FileOps::fileExists(newFileName));
        std::filesystem::path newFilePathObj(expFilePath + newFileName);
        ASSERT_TRUE(FileOps::removeFile(newFilePathObj));
        ASSERT_FALSE(fileOps.fileExists());
    }
}

TEST_F(FileOpsTests, testReadWrite)
{
    std::uintmax_t maxFileSize = 1024 * 1000;
    std::uintmax_t maxTextSize = 255;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    auto text = generateRandomText(maxTextSize);
    file.write(text);
    ASSERT_TRUE(file.fileExists());
    EXPECT_FALSE(file.isEmpty());
    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_FALSE(fileContents.empty());
    auto data = fileContents.front();
    EXPECT_EQ(text, data);
    ASSERT_TRUE(file.deleteFile());
}

// Same contract through the file sink: bytes on disk stop at the NUL, next chunk starts at byte 4096.
TEST_F(FileOpsTests, embeddedNulEndsItsChunkAndNextChunkStartsAtBoundary)
{
    auto fileName = generateRandomFileName();
    FileOps file(1024 * 1000, fileName);
    std::string rec(100, 'a');
    rec.push_back('\0');
    rec.append(5000, 'b');   // chunk 0 = 100 'a', NUL, text the NUL hides; chunk 1 = bytes from 4096 on
    file.write(std::string_view(rec));
    file.flush();
    ASSERT_TRUE(file.fileExists());
    file.readFile();
    auto contents = file.getFileContent();
    ASSERT_EQ(2u, contents.size());
    EXPECT_EQ(std::string(100, 'a'), contents.front());
    contents.pop();
    EXPECT_EQ(std::string(rec.size() - (bufferSize - 1), 'b'), contents.front());
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testAppendFile)
{
    std::uintmax_t maxFileSize = 1024 * 1000;
    std::uintmax_t maxTextSize = 1024;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    std::vector<std::string> dataQueue;
    auto text = generateRandomText(maxTextSize);
    dataQueue.push_back(text);
    file.write(text);
    ASSERT_TRUE(file.fileExists());
    for (auto cnt = 0; cnt < 200; ++cnt)
    {
        text = generateRandomText(maxTextSize);
        file.append(text);
        dataQueue.push_back(text);
    }
    EXPECT_FALSE(file.isEmpty());
    file.readFile();
    EXPECT_FALSE(file.isEmpty());
    auto fileContents = file.getFileContent();
    ASSERT_FALSE(fileContents.empty());
    for (const auto& data : dataQueue)
    {
        std::string fileData = fileContents.front();
        EXPECT_EQ(data, fileData);
        fileContents.pop();
    }
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testWriteFileWith_1_ByteBinaryData)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint8_t>(8, false, generateRandomBinary_1_Byte_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_1_ByteBinaryDataStream)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint8_t>(8, true, generateRandomBinary_1_Byte_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_2_BytesBinaryData)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint16_t>(16, false, generateRandomBinary_2_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_2_ByteBinaryDataStream)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint16_t>(16, true, generateRandomBinary_2_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_4_BytesBinaryData)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint32_t>(32, false, generateRandomBinary_4_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_4_ByteBinaryDataStream)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint32_t>(32, true, generateRandomBinary_4_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_8_BytesBinaryData)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint64_t>(64, false, generateRandomBinary_8_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_8_ByteBinaryDataStream)
{
    std::uintmax_t maxTextSize = 1024;
    testBinaryDataAndStream<uint64_t>(64, true, generateRandomBinary_8_Bytes_Data(maxTextSize));
}

TEST_F(FileOpsTests, testWriteFileWith_1_Byte_Hex_DataStream)
{
    std::uintmax_t maxTextSize = 1024;
    RandomHexGenerator hexGenerator;
    std::vector<uint8_t> hexData(maxTextSize);
    for (size_t idx = 0; idx < hexData.size(); ++idx)
        hexData[idx] = hexGenerator.get8();

    testBinaryDataAndStream<uint8_t>(8, true, hexData);
}

TEST_F(FileOpsTests, testWriteFileWith_2_Bytes_Hex_DataStream)
{
    std::uintmax_t maxTextSize = 1024;
    RandomHexGenerator hexGenerator;
    std::vector<uint16_t> hexData(maxTextSize);
    for (size_t idx = 0; idx < hexData.size(); ++idx)
        hexData[idx] = hexGenerator.get16();

    testBinaryDataAndStream<uint16_t>(16, true, hexData);
}

TEST_F(FileOpsTests, testWriteFileWith_4_Bytes_Hex_DataStream)
{
    std::uintmax_t maxTextSize = 1024;
    RandomHexGenerator hexGenerator;
    std::vector<uint32_t> hexData(maxTextSize);
    for (size_t idx = 0; idx < hexData.size(); ++idx)
        hexData[idx] = hexGenerator.get32();

    testBinaryDataAndStream<uint32_t>(32, true, hexData);
}

TEST_F(FileOpsTests, testWriteFileWith_8_Bytes_Hex_DataStream)
{
    std::uintmax_t maxTextSize = 1024;
    RandomHexGenerator hexGenerator;
    std::vector<uint64_t> hexData(maxTextSize);
    for (size_t idx = 0; idx < hexData.size(); ++idx)
        hexData[idx] = hexGenerator.get64();

    testBinaryDataAndStream<uint64_t>(64, true, hexData);
}

TEST_F(FileOpsTests, testWriteLargeDataChunk)
{
    std::uintmax_t maxFileSize = 4096 * 1000;
    std::uintmax_t maxTextSize = 3080;
    std::size_t maxLineLen = 4096;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    std::vector<std::string> dataQueue;
    for (auto cnt = 0; cnt < 200; ++cnt)
    {
        auto text = generateRandomText(maxTextSize);
        file.append(text);
        while (text.size() > maxLineLen)
        {
            auto subText = text.substr(0, maxLineLen);
            dataQueue.push_back(subText);
            text = text.substr(maxLineLen + 1);
        }
        dataQueue.push_back(text);
    }
    EXPECT_FALSE(file.isEmpty());
    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_FALSE(fileContents.empty());
    for (const auto& data : dataQueue)
    {
        std::string fileData = fileContents.front();
        EXPECT_EQ(data, fileData);
        fileContents.pop();
    }
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testReadFileBytesRange)
{
    std::uintmax_t maxFileSize = 1024;
    std::uintmax_t maxTextSize = 255;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    auto text = generateRandomText(maxTextSize);
    file.write(text);
    ASSERT_TRUE(file.fileExists());
    ASSERT_FALSE(file.isEmpty());

    std::vector<char> readBuf = {0};
    ASSERT_TRUE(FileOps::readFileByteRange(file, 0, 55, readBuf));
    for (size_t idx = 0; idx < readBuf.size(); ++idx)
        EXPECT_EQ(readBuf[idx], text[idx]);

    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testReadFileBytesRangeExceptionCase)
{
    std::uintmax_t maxFileSize = 1024;
    std::uintmax_t maxTextSize = 255;
    {
        auto fileName = generateRandomFileName();
        FileOps file(maxFileSize, fileName);
        auto text = generateRandomText(maxTextSize);
        file.write(text);
        ASSERT_TRUE(file.fileExists());
        ASSERT_FALSE(file.isEmpty());

        std::vector<char> readBuf = {0};
        ASSERT_FALSE(FileOps::readFileByteRange(file, 100, 1025, readBuf));

        auto allExceptions = file.getAllExceptions();
        EXPECT_FALSE(allExceptions.empty());
        EXPECT_EQ(static_cast<size_t>(1), allExceptions.size());
        ASSERT_TRUE(file.deleteFile());
    }
    {
        auto fileName = generateRandomFileName();
        FileOps file(maxFileSize, fileName);
        auto text = generateRandomText(maxTextSize);
        file.write(text);
        ASSERT_TRUE(file.fileExists());
        ASSERT_FALSE(file.isEmpty());

        std::vector<char> readBuf = {0};
        ASSERT_FALSE(FileOps::readFileByteRange(file, 100, 99, readBuf));

        auto allExceptions = file.getAllExceptions();
        EXPECT_FALSE(allExceptions.empty());
        EXPECT_EQ(static_cast<size_t>(1), allExceptions.size());
        ASSERT_TRUE(file.deleteFile());
    }
}

TEST_F(FileOpsTests, testReadFileLineRange)
{
    std::uintmax_t maxFileSize = 4096 * 1000;
    std::uintmax_t maxTextSize = 3080;
    std::size_t maxLineLen = 4096;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    std::vector<std::string> dataQueue;
    for (auto cnt = 0; cnt < 200; ++cnt)
    {
        auto text = generateRandomText(maxTextSize);
        file.append(text);
        while (text.size() > maxLineLen)
        {
            auto subText = text.substr(0, maxLineLen);
            dataQueue.push_back(subText);
            text = text.substr(maxLineLen + 1);
        }
        dataQueue.push_back(text);
    }
    ASSERT_TRUE(file.fileExists());
    ASSERT_FALSE(file.isEmpty());
    std::vector<std::string> readBuf;
    size_t startLineNo = 5;
    size_t endLineNo = 15;
    ASSERT_TRUE(FileOps::readFileLineRange(file, startLineNo, endLineNo, readBuf));
    EXPECT_FALSE(readBuf.empty());
    EXPECT_EQ((endLineNo - startLineNo + 1), readBuf.size()); //+1 for inclusive range
    auto dataQueueItr = dataQueue.cbegin();
    for (size_t begin = 1; begin < startLineNo; ++begin)
        ++dataQueueItr;

    for (size_t idx = 0; idx < readBuf.size(); ++idx)
    {
        EXPECT_EQ(readBuf[idx], *dataQueueItr);
        ++dataQueueItr;
    }
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testReadFileLineRangeExceptionCase)
{
    std::uintmax_t maxFileSize = 1024;
    std::uintmax_t maxTextSize = 255;
    {
        auto fileName = generateRandomFileName();
        FileOps file(maxFileSize, fileName);
        auto text = generateRandomText(maxTextSize);
        file.write(text);
        ASSERT_TRUE(file.fileExists());
        ASSERT_FALSE(file.isEmpty());

        std::vector<std::string> readBuf;
        size_t startLineNo = 15;
        size_t endLineNo = 5;
        ASSERT_FALSE(FileOps::readFileLineRange(file, startLineNo, endLineNo, readBuf));

        auto allExceptions = file.getAllExceptions();
        EXPECT_FALSE(allExceptions.empty());
        EXPECT_EQ(static_cast<size_t>(1), allExceptions.size());
        ASSERT_TRUE(file.deleteFile());
    }
    {
        auto fileName = generateRandomFileName();
        FileOps file(maxFileSize, fileName);
        auto text = generateRandomText(maxTextSize);
        file.createFile();
        ASSERT_TRUE(file.fileExists());
        ASSERT_TRUE(file.isEmpty());

        std::vector<std::string> readBuf;
        size_t startLineNo = 15;
        size_t endLineNo = 25;
        ASSERT_FALSE(FileOps::readFileLineRange(file, startLineNo, endLineNo, readBuf));

        auto allExceptions = file.getAllExceptions();
        EXPECT_FALSE(allExceptions.empty());
        EXPECT_EQ(static_cast<size_t>(1), allExceptions.size());
        ASSERT_TRUE(file.deleteFile());
    }
}

TEST_F(FileOpsTests, testClearFile)
{
    std::uintmax_t maxFileSize = 1024 * 1000;
    std::uintmax_t maxTextSize = 1024;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    std::vector<std::string> dataQueue;
    auto text = generateRandomText(maxTextSize);
    dataQueue.push_back(text);
    file.write(text);
    ASSERT_TRUE(file.fileExists());
    for (auto cnt = 0; cnt < 2; ++cnt)
    {
        text = generateRandomText(maxTextSize);
        file.append(text);
        dataQueue.push_back(text);
    }
    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_FALSE(fileContents.empty());
    std::vector<std::string> readDataQueue = {};
    while (!fileContents.empty())
    {
        auto fileData = fileContents.front();
        fileContents.pop();
        readDataQueue.emplace_back(fileData);
    }
    for (size_t idx = 0; idx < readDataQueue.size(); ++idx)
        EXPECT_EQ(dataQueue[idx], readDataQueue[idx]);

    EXPECT_TRUE(fileContents.empty());
    DataQ().swap(fileContents);
    for (size_t idx = 0; idx < 3; idx++)
        fileContents.emplace(readDataQueue[idx]);

    ASSERT_FALSE(fileContents.empty());

    file.clearFile();
    file.readFile();
    fileContents = file.getFileContent();
    ASSERT_TRUE(fileContents.empty());
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testGetFileSize)
{
    std::uintmax_t maxFileSize = 1024 * 50;
    std::uintmax_t maxTextSize = 25;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    std::vector<std::string> dataQueue;
    size_t dataWrittenByteCnt = 0;
    size_t newLineCharAdjst = 1;
    for (auto cnt = 0; cnt < 100; ++cnt)
    {
        auto text = generateRandomText(maxTextSize);
        file.append(text);
        auto currFileSize = file.getFileSize();
        dataWrittenByteCnt += text.size();
        // dataWrittenByteCnt + newLineCharAdjst --> Because while writting to a file
        // we add a new line char after each line written
        EXPECT_NEAR(currFileSize, dataWrittenByteCnt + newLineCharAdjst, 26) << " Text = " << text << std::endl;
        dataQueue.push_back(text);
        ++newLineCharAdjst; // Increment it for next new line
    }
    EXPECT_FALSE(file.isEmpty());
    ASSERT_TRUE(file.deleteFile());
}

TEST_F(FileOpsTests, testFileLimitExceed)
{
    // Test-owned directory: never scan or delete unrelated files in the working directory
    const auto dir = std::filesystem::temp_directory_path() / ("logger_limit_" + generateRandomText(8));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    std::uintmax_t maxFileSize = 1024;
    std::uintmax_t maxTextSize = 3072;
    {
        FileOps file(maxFileSize, generateRandomFileName(), dir.string());
        for (auto cnt = 0; cnt < 400; ++cnt)
            file.append(generateRandomText(maxTextSize));
        file.flush();
        EXPECT_TRUE(file.getAllExceptions().empty());
    }   // sink destroyed: every record is on disk before we inspect
    size_t cnt = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
    {
        if (entry.is_regular_file())
            ++cnt;
    }
    EXPECT_GT(cnt, static_cast<size_t>(1));   // rotation produced archives
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    EXPECT_FALSE(ec) << ec.message();
}

// Regression: records longer than one 4 KB buffer were split with one byte dropped per chunk.
TEST_F(FileOpsTests, testLongRecordKeepsEveryByte)
{
    std::string longRecord;
    for (size_t i = 0; i < 10000; ++i)
        longRecord.push_back(static_cast<char>('a' + (i % 26)));

    FileOps file(1024 * 1024, generateRandomFileName());
    file.write(longRecord);
    file.readFile();
    auto fileContents = file.getFileContent();
    std::string joined;
    while (!fileContents.empty())
    {
        joined += fileContents.front();
        fileContents.pop();
    }
    EXPECT_EQ(longRecord.size(), joined.size());
    EXPECT_EQ(longRecord, joined);
    ASSERT_TRUE(file.deleteFile());
}

// Regression: flush() only slept 200us, so a read right after writing could miss queued records.
TEST_F(FileOpsTests, testFlushWaitsForQueuedRecords)
{
    constexpr size_t lines = 3000;
    FileOps file(64 * 1024 * 1024, generateRandomFileName());
    for (size_t i = 0; i < lines; ++i)
        file.write("line_" + std::to_string(i));
    file.flush();
    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_EQ(lines, fileContents.size());
    for (size_t i = 0; i < lines; ++i)
    {
        EXPECT_EQ("line_" + std::to_string(i), fileContents.front());
        fileContents.pop();
    }
    ASSERT_TRUE(file.deleteFile());
}

// Stress: concurrent writers must not lose, duplicate or corrupt records.
TEST_F(FileOpsTests, testConcurrentWritersLoseNothing)
{
    constexpr int threads = 8;
    constexpr int perThread = 250;
    FileOps file(64 * 1024 * 1024, generateRandomFileName());
    std::vector<std::thread> writers;
    for (int t = 0; t < threads; ++t)
    {
        writers.emplace_back([&file, t]()
        {
            for (int i = 0; i < perThread; ++i)
                file.write("T" + std::to_string(t) + "_" + std::to_string(i));
        });
    }
    for (auto& w : writers)
        w.join();

    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_EQ(static_cast<size_t>(threads * perThread), fileContents.size());
    std::set<std::string> seen;
    while (!fileContents.empty())
    {
        seen.insert(fileContents.front());
        fileContents.pop();
    }
    EXPECT_EQ(static_cast<size_t>(threads * perThread), seen.size());
    for (int t = 0; t < threads; ++t)
        for (int i = 0; i < perThread; ++i)
            EXPECT_TRUE(seen.count("T" + std::to_string(t) + "_" + std::to_string(i))) << t << "_" << i;
    EXPECT_TRUE(file.getAllExceptions().empty());
    ASSERT_TRUE(file.deleteFile());
}

// Regression: rotations within the same second reused one name and rename() overwrote the earlier rotated file.
TEST_F(FileOpsTests, testFastRotationKeepsEveryRecord)
{
    const auto prefix = "rot_" + generateRandomText(8);
    constexpr int records = 400;
    {
        FileOps file(512, prefix + ".log");
        for (int i = 0; i < records; ++i)
            file.write("record_" + std::to_string(i));
        file.flush();
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    size_t rotated = 0;
    int lines = 0;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::current_path()))
    {
        if (entry.path().filename().string().rfind(prefix, 0) != 0)
            continue;
        ++rotated;
        std::ifstream in(entry.path());
        for (std::string line; std::getline(in, line);)
            ++lines;
        in.close();
        ASSERT_TRUE(FileOps::removeFile(entry.path()));
    }
    EXPECT_GT(rotated, static_cast<size_t>(2));
    EXPECT_EQ(records, lines);
}

// Regression: isEmpty() on a missing file returned early with the busy flag still set, hanging the next write.
TEST_F(FileOpsTests, testIsEmptyOnMissingFileThenWrite)
{
    FileOps file(1024 * 1024, generateRandomFileName());
    EXPECT_FALSE(file.fileExists());
    EXPECT_FALSE(file.isEmpty());
    file.write("after_isEmpty");
    file.readFile();
    auto contents = file.getFileContent();
    ASSERT_EQ(1u, contents.size());
    EXPECT_EQ("after_isEmpty", contents.front());
    ASSERT_TRUE(file.deleteFile());
}

// Regression: destruction must write every accepted record, including ones never flushed explicitly.
TEST_F(FileOpsTests, testDestructorDrainsPendingRecords)
{
    const auto fileName = generateRandomFileName();
    constexpr int records = 1000;   // spans several watcher batches
    std::filesystem::path path;
    {
        FileOps file(64 * 1024 * 1024, fileName);
        for (int i = 0; i < records; ++i)
            file.write("pending_" + std::to_string(i));
        path = file.getFilePathObj();
    }
    std::ifstream in(path);
    int lines = 0;
    for (std::string line; std::getline(in, line);)
        ++lines;
    in.close();
    EXPECT_EQ(records, lines);
    ASSERT_TRUE(FileOps::removeFile(path));
}

// Regression: writers racing on a missing/just-rotated file enqueued without the size check, and two
// rotations could pick the same archive name. Every record must land exactly once, no file over the limit.
TEST_F(FileOpsTests, testConcurrentRotationKeepsEveryRecordOnce)
{
    const auto dir = std::filesystem::temp_directory_path() / ("logger_rot_" + generateRandomText(8));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    constexpr std::uintmax_t maxFileSize = 256;
    constexpr int threads = 4;
    constexpr int perThread = 100;
    {
        FileOps file(maxFileSize, "rot.log", dir.string());
        std::vector<std::thread> writers;
        for (int t = 0; t < threads; ++t)
        {
            writers.emplace_back([&file, t]()
            {
                for (int i = 0; i < perThread; ++i)
                    file.write("T" + std::to_string(t) + "_" + std::to_string(1000 + i));   // fixed-width ids
            });
        }
        for (auto& w : writers)
            w.join();
        file.flush();
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    std::multiset<std::string> ids;
    size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
    {
        ++files;
        EXPECT_LE(std::filesystem::file_size(entry.path()), maxFileSize) << entry.path();
        std::ifstream in(entry.path());
        for (std::string line; std::getline(in, line);)
            ids.insert(line);
    }
    EXPECT_GT(files, 2u);
    ASSERT_EQ(static_cast<size_t>(threads * perThread), ids.size());
    for (int t = 0; t < threads; ++t)
        for (int i = 0; i < perThread; ++i)
            EXPECT_EQ(1u, ids.count("T" + std::to_string(t) + "_" + std::to_string(1000 + i)));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

#ifndef _WIN32
// Regression: a POSIX directory whose name ends in '\' was treated as already separated, so the
// file landed next to it ("dir\name.log") instead of inside it.
TEST_F(FileOpsTests, testPosixDirectoryEndingInBackslash)
{
    const auto dir = std::filesystem::temp_directory_path() / ("logger_bs_" + generateRandomText(8) + "\\");
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    {
        FileOps file(1024 * 1024, "inside.log", dir.string());
        EXPECT_EQ(dir, file.getFilePathObj().parent_path());
        file.write("x");
    }
    EXPECT_TRUE(std::filesystem::exists(dir / "inside.log"));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
#endif

// Regression: rotation counted payload bytes only, but every 4096-byte chunk is written with its own
// terminator, so a multi-chunk record could push the file past the limit.
TEST_F(FileOpsTests, testRotationCountsChunkTerminators)
{
    const auto dir = std::filesystem::temp_directory_path() / ("logger_chunk_" + generateRandomText(8));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    // On disk: "0123456789\n" = 11 bytes, then a 4097-byte record = 2 chunks = 4099 bytes. Together 4110.
    // With a 4109 limit the old check (11 + 4097 = 4108 < 4109) skipped rotation and produced a 4110-byte file.
    constexpr std::uintmax_t maxFileSize = 4109;
    {
        FileOps file(maxFileSize, "chunk.log", dir.string());
        file.write("0123456789");
        file.write(std::string(4097, 'y'));
        file.flush();
    }
    size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
    {
        ++files;
        EXPECT_LT(std::filesystem::file_size(entry.path()), maxFileSize) << entry.path();
    }
    EXPECT_EQ(2u, files);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// A record that fits exactly (payload + per-chunk terminators == limit) must stay in the current file.
TEST_F(FileOpsTests, testRotationExactFitDoesNotRotate)
{
    const auto dir = std::filesystem::temp_directory_path() / ("logger_fit_" + generateRandomText(8));
    ASSERT_TRUE(std::filesystem::create_directory(dir));
    // "0123456789\n" = 11 bytes + 4097-byte record as 2 chunks = 4099 bytes -> 4110 total == limit
    constexpr std::uintmax_t maxFileSize = 4110;
    {
        FileOps file(maxFileSize, "fit.log", dir.string());
        file.write("0123456789");
        file.write(std::string(4097, 'y'));
        file.flush();
    }
    size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir))
    {
        ++files;
        EXPECT_EQ(maxFileSize, std::filesystem::file_size(entry.path())) << entry.path();
    }
    EXPECT_EQ(1u, files);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

namespace
{
    struct ArchiveDir
    {
        std::filesystem::path dir = std::filesystem::temp_directory_path() / ("logger_arch_" + CommonTestDataGenerator::generateRandomText(8));
        ArchiveDir() { std::filesystem::create_directories(dir); }
        ~ArchiveDir() { std::error_code ec; std::filesystem::remove_all(dir, ec); }

        // Files in `where` named like rotated files of "app.log": app_<DDMMYYYY>_<HHMMSS>[_n].log
        static size_t archivesIn(const std::filesystem::path& where)
        {
            size_t n = 0;
            for (const auto& e : std::filesystem::directory_iterator(where))
            {
                const auto name = e.path().filename().string();
                if (name.rfind("app_", 0) == 0 && name.size() > 5 && std::isdigit(static_cast<unsigned char>(name[4])))
                    ++n;
            }
            return n;
        }
        size_t archiveCount() const { return archivesIn(dir); }                      // uncapped layout: beside the log
        std::filesystem::path archiveDir() const { return dir / "app.log.archive"; }    // capped layout
        size_t cappedArchiveCount() const { return archivesIn(archiveDir()); }
    };

    void writeRecords(FileOps& file, const int count)
    {
        for (int i = 0; i < count; ++i)
            file.write("record_" + std::to_string(i));
        file.flush();
    }

    std::string slurpFile(const std::filesystem::path& p)
    {
        std::ifstream in(p);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
}

// LOG-03: with a cap, rotation moves archives into <file name>.archive and deletes the oldest beyond the cap.
TEST(FileOpsArchiveTest, maxArchivesKeepsOnlyTheNewestInTheArchiveDirectory)
{
    ArchiveDir ad;
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(3);
        writeRecords(file, 400);
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    EXPECT_EQ(3u, ad.cappedArchiveCount());
    EXPECT_EQ(0u, ad.archiveCount()) << "capped archives must not be left beside the log file";
    EXPECT_TRUE(std::filesystem::is_regular_file(ad.dir / "app.log"));
    bool newestKept = false, oldestKept = false;
    for (const auto& e : std::filesystem::recursive_directory_iterator(ad.dir))
    {
        if (!e.is_regular_file())
            continue;
        std::ifstream in(e.path());
        for (std::string line; std::getline(in, line);)
        {
            if (line == "record_399")
                newestKept = true;
            if (line == "record_0")
                oldestKept = true;
        }
    }
    EXPECT_TRUE(newestKept);
    EXPECT_FALSE(oldestKept) << "the oldest archive was kept while newer ones were deleted";
}

// The built-in file sink flushes before it queues a record, so with queue bounds set nothing is lost and the lines are intact;
// the record limit applies to what the file receives.
TEST(FileOpsArchiveTest, queueBoundsAndRecordLimitApplyToTheFileSink)
{
    ArchiveDir ad;
    {
        FileOps file(1 << 20, "app.log", ad.dir.string());
        QueueLimits l;
        l.maxQueuedBytes = 64;
        l.maxRecordBytes = 30;
        l.policy = OverflowPolicy::DropNewest;
        file.setQueueLimits(l);
        for (int i = 0; i < 200; ++i)
            file.write("record_" + std::to_string(i));
        file.write(std::string(100, 'x'));
        file.flush();
        EXPECT_EQ(0u, file.getDroppedRecordCount()) << "the file sink flushes per record, so the bound is never hit by one producer";
        EXPECT_EQ(1u, file.getTruncatedRecordCount());
    }
    const auto text = slurpFile(ad.dir / "app.log");
    EXPECT_NE(std::string::npos, text.find("record_0\n"));
    EXPECT_NE(std::string::npos, text.find("record_199\n"));
    EXPECT_NE(std::string::npos, text.find(std::string(16, 'x') + "...[truncated]\n"));
}

// Default (no cap) keeps every archive beside the log file: layout and behaviour unchanged.
TEST(FileOpsArchiveTest, noCapKeepsEveryArchiveBesideTheLog)
{
    ArchiveDir ad;
    {
        FileOps file(512, "app.log", ad.dir.string());
        EXPECT_EQ(0u, file.getMaxArchives());
        writeRecords(file, 400);
    }
    EXPECT_GT(ad.archiveCount(), 3u);
    EXPECT_FALSE(std::filesystem::exists(ad.archiveDir()));
}

// Files in the log directory are out of reach of pruning, including another sink's active file that is
// named exactly like a rotation result of this one, and archives of a sink with a similar name.
TEST(FileOpsArchiveTest, pruningNeverReachesOtherFilesInTheLogDirectory)
{
    ArchiveDir ad;
    { std::ofstream(ad.dir / "app_01012020_000000.log") << "another sink's active file"; }
    { std::ofstream(ad.dir / "app_notes.log") << "mine"; }
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(1);
        writeRecords(file, 300);
    }
    EXPECT_EQ("another sink's active file", slurpFile(ad.dir / "app_01012020_000000.log"));
    EXPECT_EQ("mine", slurpFile(ad.dir / "app_notes.log"));
    EXPECT_EQ(1u, ad.cappedArchiveCount());
}

// Two capped sinks with similar names keep separate archive directories.
TEST(FileOpsArchiveTest, similarlyNamedSinksKeepSeparateArchiveDirectories)
{
    ArchiveDir ad;
    {
        FileOps first(512, "app.log", ad.dir.string());
        FileOps second(512, "app.log.worker.log", ad.dir.string());
        first.setMaxArchives(1);
        second.setMaxArchives(1);
        writeRecords(first, 300);
        writeRecords(second, 300);
    }
    EXPECT_EQ(1u, ad.cappedArchiveCount());
    size_t workerArchives = 0;
    for (const auto& e : std::filesystem::directory_iterator(ad.dir / "app.log.worker.log.archive"))
        if (e.path().filename().string().rfind("app.log.worker_", 0) == 0)
            ++workerArchives;
    EXPECT_EQ(1u, workerArchives);
}

// Same stem, different extension: each sink has its own archive directory (named after the full file name).
TEST(FileOpsArchiveTest, sameStemDifferentExtensionKeepsSeparateArchiveDirectories)
{
    ArchiveDir ad;
    {
        FileOps log(512, "app.log", ad.dir.string());
        FileOps txt(512, "app.txt", ad.dir.string());
        log.setMaxArchives(1);
        txt.setMaxArchives(1);
        writeRecords(log, 300);
        writeRecords(txt, 300);
    }
    EXPECT_EQ(1u, ad.archivesIn(ad.dir / "app.log.archive"));
    EXPECT_EQ(1u, ad.archivesIn(ad.dir / "app.txt.archive"));
}

#ifndef _WIN32
// An archive directory that others can write to is refused, and one we create is private.
TEST(FileOpsArchiveTest, archiveDirectoryIsPrivateAndAWorldWritableOneIsRefused)
{
    ArchiveDir ad;
    struct UmaskGuard { mode_t old = ::umask(0); ~UmaskGuard() { ::umask(old); } } umaskGuard;   // the mode below is then exactly what the library asked for
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(1);
        writeRecords(file, 100);
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    struct stat st{};
    ASSERT_EQ(0, ::stat(ad.archiveDir().c_str(), &st));
    EXPECT_EQ(0, static_cast<int>(st.st_mode & (S_IWGRP | S_IWOTH))) << "the archive directory is writable by group or others";

    ::chmod(ad.archiveDir().c_str(), 0777);
    const auto before = ad.cappedArchiveCount();
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(1);
        writeRecords(file, 100);
        EXPECT_FALSE(file.getAllExceptions().empty());
    }
    EXPECT_EQ(before, ad.cappedArchiveCount()) << "rotation used a world-writable archive directory";
}

// Once the directory is open, replacing its path with a symlink must not redirect listing, moving or
// deleting: everything goes through the descriptor taken at open time.
TEST(FileOpsArchiveTest, pinnedArchiveDirectoryIgnoresASwappedPath)
{
    ArchiveDir ad;
    const auto outside = ad.dir / "outside";
    std::filesystem::create_directories(outside);
    { std::ofstream(outside / "app_01012000_000000.log") << "must survive"; }
    std::filesystem::create_directories(ad.archiveDir());
    { std::ofstream(ad.archiveDir() / "app_01012000_000000.log") << "old"; }
    { std::ofstream(ad.archiveDir() / "app_01012001_000000.log") << "newer"; }

    std::string error;
    auto handle = logger::detail::ArchiveDir::openPinned(ad.archiveDir(), error);
    ASSERT_TRUE(handle.has_value()) << error;

    // After the open: move the real directory away and put a symlink to "outside" in its place
    std::filesystem::rename(ad.archiveDir(), ad.dir / "moved");
    std::error_code ec;
    std::filesystem::create_directory_symlink(outside, ad.archiveDir(), ec);
    ASSERT_FALSE(ec) << ec.message();

    const auto problems = logger::detail::pruneArchives(*handle, 1, "app_", ".log");
    EXPECT_TRUE(problems.empty());
    EXPECT_EQ("must survive", slurpFile(outside / "app_01012000_000000.log")) << "pruning followed the swapped path";
    EXPECT_FALSE(std::filesystem::exists(ad.dir / "moved" / "app_01012000_000000.log")) << "the oldest archive was not pruned through the handle";
    EXPECT_TRUE(std::filesystem::exists(ad.dir / "moved" / "app_01012001_000000.log"));
}

// Neither listing nor a refused open may leak descriptors, and the pinned descriptor is close-on-exec.
TEST(FileOpsArchiveTest, archiveDirectoryHandlingDoesNotLeakDescriptors)
{
    ArchiveDir ad;
    std::filesystem::create_directories(ad.archiveDir());
    { std::ofstream(ad.archiveDir() / "app_01012000_000000.log") << "x"; }
    const auto openFds = []
    {
        int n = 0;
        for (int fd = 0; fd < 1024; ++fd)
            if (::fcntl(fd, F_GETFD) != -1)
                ++n;
        return n;
    };
    const int before = openFds();
    {
        std::string error;
        auto handle = logger::detail::ArchiveDir::openPinned(ad.archiveDir(), error);
        ASSERT_TRUE(handle.has_value()) << error;
        for (int i = 0; i < 300; ++i)
        {
            std::error_code ec;
            EXPECT_EQ(1u, handle->names(ec).size());
        }
        EXPECT_EQ(before + 1, openFds()) << "listing left a descriptor open";
    }
    EXPECT_EQ(before, openFds()) << "the handle did not close its descriptor";

    ::chmod(ad.archiveDir().c_str(), 0777);   // refused after the open: the descriptor must still be closed
    for (int i = 0; i < 300; ++i)
    {
        std::string error;
        EXPECT_FALSE(logger::detail::ArchiveDir::openPinned(ad.archiveDir(), error).has_value());
    }
    EXPECT_EQ(before, openFds()) << "a refused open leaked descriptors";
}
#endif

// A symlink with an archive-style name inside the archive directory is removed itself; its target is never
// touched, and the target's modification time plays no part in which real archives survive (ranking is by name).
TEST(FileOpsArchiveTest, prunedSymlinkArchiveLeavesItsTarget)
{
    ArchiveDir ad;
    std::filesystem::create_directories(ad.archiveDir());
    const auto victim = ad.dir / "victim.txt";
    { std::ofstream(victim) << "precious"; }   // newer than anything else here
    std::error_code ec;
    std::filesystem::create_symlink(victim, ad.archiveDir() / "app_01012000_000000.log", ec);
    if (ec)
        GTEST_SKIP() << "cannot create symlinks here: " << ec.message();
    std::filesystem::create_symlink(ad.dir / "does_not_exist", ad.archiveDir() / "app_01012001_000000.log");   // dangling
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(2);
        writeRecords(file, 300);
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    EXPECT_FALSE(std::filesystem::is_symlink(ad.archiveDir() / "app_01012000_000000.log"));
    EXPECT_FALSE(std::filesystem::is_symlink(ad.archiveDir() / "app_01012001_000000.log"));
    EXPECT_EQ(2u, ad.cappedArchiveCount());
    EXPECT_EQ("precious", slurpFile(victim));
}

// The archive directory itself must be a real directory: a symlink there would redirect archives elsewhere.
TEST(FileOpsArchiveTest, archiveDirectoryThatIsASymlinkIsRefused)
{
    ArchiveDir ad;
    const auto elsewhere = ad.dir / "elsewhere";
    std::filesystem::create_directories(elsewhere);
    std::error_code ec;
    std::filesystem::create_directory_symlink(elsewhere, ad.archiveDir(), ec);
    if (ec)
        GTEST_SKIP() << "cannot create symlinks here: " << ec.message();
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(2);
        writeRecords(file, 100);
        EXPECT_FALSE(file.getAllExceptions().empty());
    }
    EXPECT_EQ(0u, ad.archivesIn(elsewhere)) << "an archive was moved through the symlinked archive directory";
}

// Rotation order comes from the name, not from the clock: with identical mtimes, _10 is newer than _2.
TEST(FileOpsArchiveTest, equalTimestampsStillDeleteOldestFirst)
{
    ArchiveDir ad;
    std::filesystem::create_directories(ad.archiveDir());
    const auto same = std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
    for (const auto* name : {"app_01012020_000000.log", "app_01012020_000000_2.log", "app_01012020_000000_10.log"})
    {
        { std::ofstream(ad.archiveDir() / name) << name; }
        std::filesystem::last_write_time(ad.archiveDir() / name, same);
    }
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(2);
        for (int i = 0; i < 10; ++i)
            file.write(std::string(60, 'x'));   // ~610 bytes in a 512-byte file: exactly one rotation
        file.flush();
        EXPECT_TRUE(file.getAllExceptions().empty());
    }
    EXPECT_FALSE(std::filesystem::exists(ad.archiveDir() / "app_01012020_000000.log"));
    EXPECT_FALSE(std::filesystem::exists(ad.archiveDir() / "app_01012020_000000_2.log"));
    EXPECT_TRUE(std::filesystem::exists(ad.archiveDir() / "app_01012020_000000_10.log"));
    EXPECT_EQ(2u, ad.cappedArchiveCount());
}

// Many rotations inside one second with a cap of 1: the surviving archive must be the newest one, i.e.
// it directly precedes the active file. ("First free suffix" naming used to give a pruned plain name
// back to a newer archive, which then sorted as the oldest and was deleted.)
TEST(FileOpsArchiveTest, sameSecondRotationsKeepTheNewestArchive)
{
    ArchiveDir ad;
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.setMaxArchives(1);
        writeRecords(file, 400);
    }
    const auto firstLine = [](const std::filesystem::path& p) { std::ifstream in(p); std::string l; std::getline(in, l); return l; };
    const auto lastLine = [](const std::filesystem::path& p) { std::ifstream in(p); std::string l, last; while (std::getline(in, l)) last = l; return last; };
    std::filesystem::path archive;
    for (const auto& e : std::filesystem::directory_iterator(ad.archiveDir()))
        archive = e.path();
    ASSERT_EQ(1u, ad.cappedArchiveCount());
    const auto number = [](const std::string& line) { return std::stoi(line.substr(line.find('_') + 1)); };
    EXPECT_EQ(number(lastLine(archive)) + 1, number(firstLine(ad.dir / "app.log")))
        << "the kept archive is not the one just before the active file";
}

#ifndef _WIN32
// A directory that can be written and searched but not listed must not stop uncapped rotation: the
// rotated file is named by probing, every record is kept, and nothing is renamed over an existing archive.
TEST(FileOpsArchiveTest, unlistableDirectoryStillRotatesWithoutLosingRecords)
{
    if (::geteuid() == 0)
        GTEST_SKIP() << "permissions do not restrict root";
    ArchiveDir ad;
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::permissions(p, std::filesystem::perms::owner_all, ec); } } restore{ad.dir};
    {
        FileOps file(512, "app.log", ad.dir.string());
        file.write("first");
        file.flush();
        // write + search, but no read: opening and renaming still work, listing does not
        std::filesystem::permissions(ad.dir, std::filesystem::perms::owner_write | std::filesystem::perms::owner_exec);
        for (int i = 0; i < 40; ++i)
            file.write("record_" + std::to_string(i) + std::string(54, 'x'));   // forces several rotations in one second
        file.flush();
        EXPECT_TRUE(file.getAllExceptions().empty());
        std::filesystem::permissions(ad.dir, std::filesystem::perms::owner_all);
    }
    int lines = 0;
    std::set<std::string> seen;
    for (const auto& e : std::filesystem::directory_iterator(ad.dir))
    {
        std::ifstream in(e.path());
        for (std::string line; std::getline(in, line);)
        {
            ++lines;
            seen.insert(line.substr(0, line.find('x')));
        }
    }
    EXPECT_EQ(41, lines) << "a record was lost or overwritten";
    EXPECT_GT(ad.archiveCount(), 1u);
}
#endif
